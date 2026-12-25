#include "weight_store.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>

namespace mk {

static constexpr double kAgeTokens = 256;  // usage counts fade by 1/e over this many tokens

WeightStore::WeightStore(const std::string& path, bool native_x3, int io_threads) : native_x3_(native_x3) {
    buffered_.open(path); direct_.open(path, true); dir = read_pack_dir(buffered_);
    auto np = std::filesystem::path(path).parent_path() / dir.ngram_file; ngram_.open(np.string());
    // Everything except experts and the row tables is loaded now, with direct reads so the OS cache is not filled twice.
    uint64_t total = 0;
    for (auto& [n, m] : dir.mats) total += align_up(m.bytes, kPage);
    for (auto& [n, v] : dir.vecs) total += align_up(v.n * 4, kPage);
    hold_.emplace_back(total); resident_bytes_ = total;
    uint8_t* p = hold_[0].p;
    auto load = [&](uint64_t off, uint64_t bytes) {
        for (uint64_t o = 0; o < bytes; o += 32 << 20) direct_.read_at(p + o, align_up(std::min<uint64_t>(bytes - o, 32 << 20), kPage), off + o);
        auto* r = p; p += align_up(bytes, kPage); return r;
    };
    for (auto& [n, m] : dir.mats) mat_[n] = load(m.off, m.bytes);
    for (auto& [n, v] : dir.vecs) vec_[n] = load(v.off, v.n * 4);
    per_layer_ = (int)dir.i("expert_count");
    for (int t = 0; t < io_threads; t++) io_.emplace_back([this] { io_loop(); });
}
WeightStore::~WeightStore() {
    { std::lock_guard<std::mutex> l(m_); stop_ = true; }
    cv_.notify_all(); for (auto& t : io_) t.join();
}

void WeightStore::init_cache(uint64_t ram) {
    auto& E = dir.experts[0]; slot_bytes_ = 0;
    if (native_x3_) slot_bytes_ = dir.expert_bytes;
    else for (auto& p : E.part) slot_bytes_ += align_up(qmat_bytes(p.fmt == Fmt::X3 ? Fmt::N4 : p.fmt, p.rows, p.nc), 64);
    slot_bytes_ = align_up(slot_bytes_, kPage);
    const size_t all = dir.experts.size() * per_layer_;
    nslots_ = std::min<size_t>(ram / slot_bytes_, all);
    if (nslots_ < 320) throw std::runtime_error("the RAM budget is too small: it must leave at least " + std::to_string(320 * slot_bytes_ / 1000000) + " MB for experts");
    arena_.reset(nslots_ * slot_bytes_); slots_ = std::make_unique<Slot[]>(nslots_);
    where_.assign(all, -1); score_.assign(all, 0);
}

QMat WeightStore::mat(const std::string& n) const {
    auto it = dir.mats.find(n); if (it == dir.mats.end()) throw std::runtime_error("missing matrix " + n);
    QMat m; m.fmt = it->second.fmt; m.lut = it->second.lut; m.nr = it->second.nr; m.nc = it->second.nc; m.data = mat_.at(n); return m;
}
const float* WeightStore::vec(const std::string& n) const {
    auto it = vec_.find(n); if (it == vec_.end()) throw std::runtime_error("missing vector " + n); return reinterpret_cast<const float*>(it->second);
}

void WeightStore::bind(Slot& s, int layer, uint8_t* p) const {
    auto& E = dir.experts[layer]; QMat* q[3] = {&s.e.gate, &s.e.up, &s.e.down}; size_t o = 0;
    for (int i = 0; i < 3; i++) {
        auto& m = E.part[i]; const bool ex = !native_x3_ && m.fmt == Fmt::X3;
        q[i]->fmt = ex ? Fmt::N4 : m.fmt; q[i]->lut = m.lut; q[i]->nr = m.nr; q[i]->nc = m.nc;
        if (native_x3_) o = m.off;
        q[i]->data = p + o; o += align_up(qmat_bytes(q[i]->fmt, m.rows, m.nc), 64);
    }
}

double WeightStore::weight_now() const { return std::exp(std::min(clock_ / kAgeTokens, 600.0)); }

int WeightStore::find_victim(double max_score) {
    int best = -1; double bs = std::numeric_limits<double>::infinity();
    for (size_t s = 0; s < nslots_; s++) {
        auto& x = slots_[s]; const int st = x.state.load(std::memory_order_acquire);
        if (st == FREE || st == FAILED) return (int)s;
        if (x.pins || st != READY) continue;
        double v = score_[x.key]; if (v < bs) { bs = v; best = (int)s; }
    }
    return bs <= max_score ? best : -1;
}
int WeightStore::start_load(int k, bool urgent, double max_score) {
    int s = find_victim(max_score); if (s < 0) return -1;
    auto& x = slots_[s]; if (x.key >= 0) where_[x.key] = -1;
    x.key = k; x.pins = 0; x.speculative = !urgent; x.state.store(LOADING, std::memory_order_release); where_[k] = s;
    { std::lock_guard<std::mutex> l(m_); if (urgent) queue_.push_front(s); else queue_.push_back(s); }
    cv_.notify_one(); return s;
}

void WeightStore::acquire(int layer, int* ids, int n) {
    if (clock_ / kAgeTokens > 500) { double k = 1 / weight_now(); for (double& s : score_) s *= k; clock_ = 0; }
    const double w = weight_now(); int front = 0;
    for (int i = 0; i < n; i++) {  // pin what is here first, so loading the rest cannot evict it
        int k = key(layer, ids[i]), s = where_[k]; score_[k] += w;
        if (s >= 0 && slots_[s].state.load(std::memory_order_acquire) == FAILED) { where_[k] = -1; slots_[s].key = -1; s = -1; }
        if (s < 0) continue;
        slots_[s].pins++; stats.hits++; if (slots_[s].speculative) { slots_[s].speculative = false; stats.prefetch_used++; }
        std::swap(ids[front++], ids[i]);
    }
    for (int i = front; i < n; i++) {
        int s = start_load(key(layer, ids[i]), true, std::numeric_limits<double>::infinity());
        if (s < 0) throw std::runtime_error("expert cache exhausted");
        slots_[s].pins++; stats.misses++;
    }
    std::stable_partition(ids, ids + front, [&](int id) { return resident(layer, id); });
}
void WeightStore::prefetch(int layer, const int* ids, int n) {
    for (int i = 0; i < n; i++) {
        int k = key(layer, ids[i]); if (where_[k] >= 0) continue;
        if (start_load(k, false, weight_now()) >= 0) stats.prefetched++;
    }
}
const Expert& WeightStore::wait(int layer, int id) {
    auto& s = slots_[where_[key(layer, id)]]; int st;
    for (int i = 0; (st = s.state.load(std::memory_order_acquire)) == LOADING; i++) if (i > 200) std::this_thread::yield();
    if (st != READY) throw std::runtime_error("reading an expert from disk failed");
    return s.e;
}
void WeightStore::release(int layer, const int* ids, int n) { for (int i = 0; i < n; i++) slots_[where_[key(layer, ids[i])]].pins--; }

void WeightStore::io_loop() {
    Buffer staging; 
    for (;;) {
        int si;
        { std::unique_lock<std::mutex> l(m_); cv_.wait(l, [&] { return stop_ || !queue_.empty(); }); if (stop_) return; si = queue_.front(); queue_.pop_front(); }
        Slot& s = slots_[si]; const int layer = s.key / per_layer_, id = s.key % per_layer_; uint8_t* p = arena_.p + si * slot_bytes_;
        auto& E = dir.experts[layer]; const uint64_t off = E.off + uint64_t(id) * dir.expert_bytes;
        try {
            if (native_x3_) direct_.read_at(p, dir.expert_bytes, off);
            else {
                if (!staging.n) staging.reset(dir.expert_bytes);
                direct_.read_at(staging.p, dir.expert_bytes, off); size_t o = 0;
                for (auto& m : E.part) {
                    const uint8_t* src = staging.p + m.off;
                    if (m.fmt == Fmt::X3) {
                        const size_t a = group_layout(Fmt::X3, m.nc).stride, b = group_layout(Fmt::N4, m.nc).stride;
                        for (int g = 0; g < m.nr / kRows; g++) expand_x3_group(src + a * g, m.nc, p + o + b * g);
                        o += align_up(b * (m.nr / kRows), 64);
                    } else { std::memcpy(p + o, src, m.bytes); o += align_up(m.bytes, 64); }
                }
            }
            bind(s, layer, p); s.state.store(READY, std::memory_order_release);
        } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); s.state.store(FAILED, std::memory_order_release); }
    }
}

void WeightStore::read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const {
    std::vector<uint8_t> b(t.row_bytes);
    for (int i = 0; i < n; i++) { f.read_at(b.data(), b.size(), t.off + rows[i] * t.row_bytes); dequant_row(t.type, b.data(), out + i * stride, t.dim); }
}

}  // namespace mk

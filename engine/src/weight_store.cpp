#include "weight_store.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>

namespace mk {

static constexpr double kAgeTokens = 16;  // usage counts fade by 1/e over this many tokens; longer memories miss more often in recorded runs

WeightStore::WeightStore(const std::string& path, bool native_x3, int io_threads) : native_x3_(native_x3), io_(256, io_threads) {
    buffered_.open(path); direct_.open(path, true); dir = read_pack_dir(buffered_);
    if (!dir.ngram_file.empty()) ngram_.open((std::filesystem::path(path).parent_path() / dir.ngram_file).string());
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
    per_layer_ = dir.ints.count("expert_count") ? (int)dir.i("expert_count") : 0;
}
WeightStore::~WeightStore() = default;

uint64_t WeightStore::loaded_bytes(int l) const {
    uint64_t n = 0; if (native_x3_) return dir.expert_size(l);
    for (auto& p : dir.experts[l].part) n += align_up(qmat_bytes(p.fmt == Fmt::X3 ? Fmt::N4 : p.fmt, p.rows, p.nc), 64);
    return std::max(align_up(n, kPage), dir.expert_size(l));
}
void WeightStore::init_cache(uint64_t ram) {
    const int layers = (int)dir.experts.size(); pools_.clear(); pool_of_.clear(); if (!layers) return;
    std::vector<int> users, need;
    for (int l = 0; l < layers; l++) {
        if (!dir.experts[l].part[0].nc) { pool_of_.push_back(-1); continue; }  // a layer without experts
        const uint64_t b = loaded_bytes(l); size_t i = 0; while (i < pools_.size() && pools_[i].bytes != b) i++;
        if (i == pools_.size()) { pools_.push_back({b, 0, 0}); users.push_back(0); need.push_back(0); }
        pool_of_.push_back((int)i); users[i]++; need[i] = std::max(need[i], l < dir.i("layers") ? per_layer_ + 64 : 32);
    }
    // A layer may need all its experts at once; the draft layer only ever runs one token. What is left is shared in proportion to the bytes each size stands for.
    uint64_t least = 0; double weight = 0; for (size_t i = 0; i < pools_.size(); i++) { pools_[i].count = std::min(need[i], users[i] * per_layer_); least += pools_[i].bytes * pools_[i].count; weight += double(pools_[i].bytes) * users[i]; }
    if (ram < least) throw std::runtime_error("the RAM budget is too small: it must leave at least " + std::to_string(least / 1000000) + " MB for experts");
    uint64_t left = ram - least, total = 0; nslots_ = 0;
    for (size_t i = 0; i < pools_.size(); i++) {
        auto& p = pools_[i]; p.count = (int)std::min<uint64_t>(p.count + uint64_t(left * (p.bytes * users[i] / weight)) / p.bytes, uint64_t(users[i]) * per_layer_);
        p.first = (int)nslots_; nslots_ += p.count; total += p.bytes * p.count;
    }
    arena_.reset(total); slots_ = std::make_unique<Slot[]>(nslots_); uint8_t* at = arena_.p;
    for (auto& p : pools_) for (int i = 0; i < p.count; i++, at += p.bytes) slots_[p.first + i].p = at;
    where_.assign(size_t(layers) * per_layer_, -1); score_.assign(where_.size(), 0);
}

QMat WeightStore::mat(const std::string& n) const {
    auto it = dir.mats.find(n); if (it == dir.mats.end()) throw std::runtime_error("missing matrix " + n);
    QMat m; m.fmt = it->second.fmt; m.lut = it->second.lut; m.nr = it->second.nr; m.nc = it->second.nc; m.pad = it->second.pad; m.data = mat_.at(n); return m;
}
const float* WeightStore::vec(const std::string& n) const {
    auto it = vec_.find(n); if (it == vec_.end()) throw std::runtime_error("missing vector " + n); return reinterpret_cast<const float*>(it->second);
}

void WeightStore::bind(Slot& s, int layer, uint8_t* p) const {
    auto& E = dir.experts[layer]; QMat* q[3] = {&s.e.gate, &s.e.up, &s.e.down}; size_t o = 0;
    for (int i = 0; i < 3; i++) {
        auto& m = E.part[i]; const bool ex = !native_x3_ && m.fmt == Fmt::X3;
        q[i]->fmt = ex ? Fmt::N4 : m.fmt; q[i]->lut = m.lut; q[i]->nr = m.nr; q[i]->nc = m.nc; q[i]->pad = m.pad;
        if (native_x3_) o = m.off;
        q[i]->data = p + o; o += align_up(qmat_bytes(q[i]->fmt, m.rows, m.nc), 64);
    }
}

double WeightStore::weight_now() const { return std::exp(std::min(clock_ / kAgeTokens, 600.0)); }

int WeightStore::find_victim(const Pool& pool, double max_score) {
    int best = -1; double bs = std::numeric_limits<double>::infinity();
    for (int s = pool.first; s < pool.first + pool.count; s++) {
        auto& x = slots_[s]; const int st = x.state.load(std::memory_order_acquire);
        if (st == FREE || (st == FAILED && !x.pins)) return s;
        if (x.pins || (st != READY && st != RAW)) continue;
        double v = score_[x.key]; if (v < bs) { bs = v; best = s; }
    }
    return bs <= max_score ? best : -1;
}
int WeightStore::start_load(int k, bool urgent, double max_score) {
    const int layer = k / per_layer_; const Pool& pool = pools_[pool_of_[layer]];
    int s = find_victim(pool, max_score); for (int i = 0; s < 0 && urgent && i < 1000000; i++) { io_.poll(); std::this_thread::yield(); s = find_victim(pool, max_score); }  // everything is being read
    if (s < 0) return -1;
    auto& x = slots_[s]; if (x.key >= 0) where_[x.key] = -1;
    x.key = k; x.pins = 0; x.speculative = !urgent; x.state.store(LOADING, std::memory_order_release); where_[k] = s; bind(x, layer, x.p);
    // The compact form goes to the end of the slot, so that it can be expanded in place from the front.
    const size_t n = dir.expert_size(layer); const uint64_t off = dir.experts[layer].off + uint64_t(k % per_layer_) * n;
    io_.read(direct_, native_x3_ ? x.p : x.p + pool.bytes - n, n, off, &x.state, native_x3_ ? READY : RAW, FAILED); stats.bytes_read += n; return s;
}
void WeightStore::expand(Slot& s) {
    const int layer = s.key / per_layer_; uint8_t* p = s.p; auto& E = dir.experts[layer]; const size_t n = dir.expert_size(layer);
    static thread_local std::vector<uint8_t> tmp; tmp.resize(n); std::memcpy(tmp.data(), p + pools_[pool_of_[layer]].bytes - n, n); size_t o = 0;
    for (auto& m : E.part) {
        const uint8_t* src = tmp.data() + m.off;
        if (m.fmt == Fmt::X3) {
            const size_t a = group_layout(Fmt::X3, m.nc).stride, b = group_layout(Fmt::N4, m.nc).stride;
            for (int g = 0; g < m.nr / kRows; g++) expand_x3_group(src + a * g, m.nc, p + o + b * g);
            o += align_up(b * (m.nr / kRows), 64);
        } else { std::memcpy(p + o, src, m.bytes); o += align_up(m.bytes, 64); }
    }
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
    if (front < n) io_.flush();
    std::stable_partition(ids, ids + front, [&](int id) { return resident(layer, id); });
}
void WeightStore::prefetch(int layer, const int* ids, int n) {
    for (int i = 0; i < n; i++) {
        int k = key(layer, ids[i]); if (where_[k] >= 0) continue;
        if (start_load(k, false, weight_now()) >= 0) stats.prefetched++;
    }
    io_.flush();
}
const Expert& WeightStore::wait(int layer, int id) {
    auto& s = slots_[where_[key(layer, id)]]; io_.wait(s.state, LOADING); int st = RAW;
    if (s.state.compare_exchange_strong(st, EXPANDING, std::memory_order_acq_rel)) { expand(s); s.state.store(st = READY, std::memory_order_release); }
    while (st == EXPANDING) { std::this_thread::yield(); st = s.state.load(std::memory_order_acquire); }
    if (st != READY) throw std::runtime_error("reading an expert from disk failed");
    return s.e;
}
void WeightStore::release(int layer, const int* ids, int n) { for (int i = 0; i < n; i++) slots_[where_[key(layer, ids[i])]].pins--; }

void WeightStore::read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const {
    std::vector<uint8_t> b(t.row_bytes);
    for (int i = 0; i < n; i++) { f.read_at(b.data(), b.size(), t.off + rows[i] * t.row_bytes); dequant_row(t.type, b.data(), out + i * stride, t.dim); }
}

}  // namespace mk

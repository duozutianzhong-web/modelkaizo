#include "kv_store.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace mk {

KvStore::KvStore(int layers, int slots, size_t ram_blocks, const std::string& path, int io_threads)
    : layers_(layers), slots_(slots), ram_(std::min(ram_blocks, size_t(layers) * slots) * kBlock),
      entries_(std::min(ram_blocks, size_t(layers) * slots)), where_(size_t(layers) * slots, -1), io_(512, path.empty() ? 0 : io_threads) {
    if (!path.empty()) { staging_.reset(size_t(4) << 20); file_.open_rw(path + ".kv"); read_.open(path + ".kv", true); rec_.open_rw(path + ".rec"); }
    else if (entries_.size() < size_t(layers) * slots) throw std::runtime_error("attention memory needs a file when it does not fit in RAM");
    else rec_ram_.reset(size_t(layers) * align_up(slots, 1024) * sizeof(BlockRecord));
}
// Layers alternate in 4MB extents, so the file only grows as far as the conversation has.
uint64_t KvStore::offset(int64_t k) const {
    const int64_t layer = k / slots_, slot = k % slots_; return (uint64_t(slot / 1024) * layers_ + layer) * (1024 * kBlock) + uint64_t(slot % 1024) * kBlock;
}
int KvStore::take(int64_t k) {
    for (size_t tries = 0; tries <= 2 * entries_.size(); tries++) {
        Entry& e = entries_[hand_]; const int i = (int)hand_; hand_ = hand_ + 1 == entries_.size() ? 0 : hand_ + 1;
        if (e.pins) continue;
        if (e.key >= 0 && e.used) { e.used = false; continue; }
        if (e.key >= 0) where_[e.key] = -1;
        e = {k, 1, true}; where_[k] = i; return i;
    }
    throw std::runtime_error("attention cache exhausted: too many blocks are in use at once");
}
int8_t* KvStore::create(int layer, int slot) {
    const int64_t k = key(layer, slot); if (where_[k] >= 0) discard(layer, slot);
    int8_t* p = ram_.as<int8_t>() + size_t(take(k)) * kBlock; std::memset(p, 0, kBlock); return p;
}
int8_t* KvStore::reopen(int layer, int slot) {
    std::vector<const int8_t*> ptr(slot + 1); pin(layer, &slot, 1, ptr.data()); return const_cast<int8_t*>(ptr[slot]);
}
void KvStore::finish(int layer, const int* slots, int n) {
    if (file_.is_open()) for (int i = 0; i < n;) {  // neighbouring blocks go out in one write
        int m = 1; while (i + m < n && m < 64 && slots[i + m] == slots[i] + m && slots[i + m] % 1024) m++;
        if (m == 1) write(layer, slots[i]);
        else {
            std::vector<uint8_t> b(size_t(m) * kBlock);
            for (int j = 0; j < m; j++) std::memcpy(&b[size_t(j) * kBlock], ram_.p + size_t(where_[key(layer, slots[i + j])]) * kBlock, kBlock);
            file_.write_at(b.data(), b.size(), offset(key(layer, slots[i])));
        }
        i += m;
    }
    for (int i = 0; i < n; i++) entries_[where_[key(layer, slots[i])]].pins--;
}
void KvStore::write(int layer, int slot) {
    if (file_.is_open()) file_.write_at(ram_.p + size_t(where_[key(layer, slot)]) * kBlock, kBlock, offset(key(layer, slot)));
}
void KvStore::put_records(int layer, int slot, const BlockRecord* r, int n) {
    while (n > 0) {
        const int m = std::min(n, 1024 - slot % 1024); const uint64_t o = record_offset(layer, slot);
        if (rec_.is_open()) rec_.write_at(r, size_t(m) * sizeof *r, o); else std::memcpy(rec_ram_.p + o, r, size_t(m) * sizeof *r);
        r += m; slot += m; n -= m;
    }
}
void KvStore::get_records(int layer, int slot, BlockRecord* r, int n) const {
    while (n > 0) {
        const int m = std::min(n, 1024 - slot % 1024); const uint64_t o = record_offset(layer, slot);
        if (rec_.is_open()) rec_.read_at(r, size_t(m) * sizeof *r, o); else std::memcpy(r, rec_ram_.p + o, size_t(m) * sizeof *r);
        r += m; slot += m; n -= m;
    }
}
void KvStore::sync() { if (file_.is_open()) { file_.sync(); rec_.sync(); } }
void KvStore::discard(int layer, int slot) { auto& w = where_[key(layer, slot)]; if (w >= 0) { entries_[w] = {}; w = -1; } }

void KvStore::pin(int layer, const int* slots, int n, const int8_t** ptr) {
    std::vector<int> miss;
    for (int i = 0; i < n; i++) {
        const int w = where_[key(layer, slots[i])]; if (w < 0) { miss.push_back(slots[i]); continue; }
        entries_[w].pins++; entries_[w].used = true; ptr[slots[i]] = ram_.as<int8_t>() + size_t(w) * kBlock;
    }
    stats.hits += n - miss.size(); stats.misses += miss.size();
    if (miss.empty()) return;
    const double t0 = now_s(); std::sort(miss.begin(), miss.end());
    for (int s : miss) ptr[s] = ram_.as<int8_t>() + size_t(take(key(layer, s))) * kBlock;
    // Neighbouring blocks are fetched with one read.
    std::vector<std::pair<int, int>> runs;
    for (int i = 0; i < (int)miss.size(); i++) {
        if (!runs.empty()) { auto& r = runs.back(); const int last = miss[r.first + r.second - 1]; if (miss[i] == last + 1 && r.second < 16 && miss[i] % 1024) { r.second++; continue; } }
        runs.push_back({i, 1});
    }
    stats.reads += runs.size(); bool bad = false;
    for (size_t from = 0; from < runs.size();) {  // single blocks go straight to their place
        std::vector<uint8_t*> at; size_t used = 0, to = from;
        for (; to < runs.size(); to++) {
            const size_t need = runs[to].second > 1 ? size_t(runs[to].second) * kBlock : 0; if (used + need > staging_.n) break;
            at.push_back(need ? staging_.p + used : (uint8_t*)const_cast<int8_t*>(ptr[miss[runs[to].first]])); used += need;
        }
        std::vector<std::atomic<int>> done(to - from);
        for (size_t i = from; i < to; i++) io_.read(read_, at[i - from], size_t(runs[i].second) * kBlock, offset(key(layer, miss[runs[i].first])), &done[i - from], 1, 2);
        io_.flush();
        for (size_t i = from; i < to; i++) {
            auto& d = done[i - from]; io_.wait(d, 0); if (d.load() != 1) { bad = true; continue; }
            if (runs[i].second > 1) for (int j = 0; j < runs[i].second; j++) std::memcpy(const_cast<int8_t*>(ptr[miss[runs[i].first + j]]), at[i - from] + size_t(j) * kBlock, kBlock);
        }
        from = to;
    }
    if (bad) throw std::runtime_error("reading attention memory from disk failed");
    stats.wait_s += now_s() - t0;
}
void KvStore::unpin(int layer, const int* slots, int n) { for (int i = 0; i < n; i++) entries_[where_[key(layer, slots[i])]].pins--; }

}  // namespace mk

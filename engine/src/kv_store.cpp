#include "kv_store.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace mk {

KvStore::KvStore(int layers, int slots, size_t ram_blocks, const std::string& path, int io_threads)
    : layers_(layers), slots_(slots), ram_(std::min(ram_blocks, size_t(layers) * slots) * kBlock),
      entries_(std::min(ram_blocks, size_t(layers) * slots)), where_(size_t(layers) * slots, -1), io_(512, path.empty() ? 0 : io_threads) {
    if (!path.empty()) { staging_.reset(size_t(4) << 20); file_.open_rw(path + ".kv", kOneWay); read_.open(path + ".kv", true); rec_.open_rw(path + ".rec");
        for (size_t i = 0; i < ram_.n; i += kPage) ((volatile uint8_t*)ram_.p)[i] = 0;  // take the memory now, not as the conversation grows
    }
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
        if (size_t(i) >= high_) { high_ = size_t(i) + 1; if (claim_) claim_(ram_.p + high_ * kBlock); }
        e = {k, 1, true, false, 0}; where_[k] = i; return i;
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

void KvStore::pin(int layer, const int* slots, int n, const int8_t** ptr) { if (start(layer, slots, n, ptr, false)) finish_reads(); }
void KvStore::expect(int layer, const int* slots, int n) {
    for (int i = 0; i < n; i++) if (const int64_t k = key(layer, slots[i]); where_[k] < 0) {
        const int w = take(k); entries_[w].late = true; entries_[w].run = (int)runs_.size(); runs_.push_back({(int)miss_.size(), 1, nullptr}); miss_.push_back(w); done_.emplace_back(0);
        stats.misses++; stats.reads++; early_++;
    }
    if (asked_ < runs_.size()) ask();
}
bool KvStore::start(int layer, const int* slots, int n, const int8_t** ptr, bool at_once) {
    std::vector<int> miss; const size_t r0 = runs_.size(), m0 = miss_.size(); size_t staged = 0;
    for (int i = 0; i < n; i++) {
        const int w = where_[key(layer, slots[i])]; if (w < 0) { miss.push_back(slots[i]); continue; }
        stats.hits += !entries_[w].late; entries_[w].pins++; entries_[w].used = true; ptr[slots[i]] = ram_.as<int8_t>() + size_t(w) * kBlock;
    }
    stats.misses += miss.size(); std::sort(miss.begin(), miss.end());
    for (int v : miss) { const int w = take(key(layer, v)); entries_[w].late = true; miss_.push_back(w); ptr[v] = ram_.as<int8_t>() + size_t(w) * kBlock; }
    // Neighbouring blocks are fetched with one read.
    for (int i = 0; i < (int)miss.size(); i++) {
        const bool joins = runs_.size() > r0 && miss[i] == miss[i - 1] + 1 && runs_.back().n < 16 && miss[i] % 1024 && (!at_once || (staged + 2) * kBlock <= staging_.n);
        if (joins) staged += runs_.back().n++ == 1 ? 2 : 1; else { runs_.push_back({int(m0) + i, 1, nullptr}); done_.emplace_back(0); }
        entries_[miss_[m0 + i]].run = (int)runs_.size() - 1;
    }
    stats.reads += runs_.size() - r0; open_ = runs_.size() > r0; return !runs_.empty();
}
void KvStore::ask() {  // as many reads as there is room for
    size_t used = 0;
    for (; asked_ < runs_.size(); asked_++) {
        Run& r = runs_[asked_]; const size_t need = r.n > 1 ? size_t(r.n) * kBlock : 0; if (used + need > staging_.n) break;
        const int w = miss_[r.from]; r.at = need ? staging_.p + used : ram_.p + size_t(w) * kBlock; used += need;  // single blocks go straight to their place
        io_.read(read_, r.at, size_t(r.n) * kBlock, offset(entries_[w].key), &done_[asked_], 1, 2);
    }
    io_.flush();
}
// Waits for one read and puts its blocks in place. States: 0 under way, 1 read, 2 failed, 3 being copied, 4 in place.
bool KvStore::land(size_t i) {
    auto& d = done_[i]; Run& r = runs_[i]; io_.wait(d, 0); if (d.load(std::memory_order_acquire) == 2) return false;
    if (r.n == 1) return true;
    if (int is = 1; d.compare_exchange_strong(is, 3)) { for (int j = 0; j < r.n; j++) std::memcpy(ram_.p + size_t(miss_[r.from + j]) * kBlock, r.at + size_t(j) * kBlock, kBlock); d.store(4, std::memory_order_release); }
    else while (d.load(std::memory_order_acquire) == 3) std::this_thread::yield();
    return true;
}
void KvStore::await(int layer, int slot) { land((size_t)entries_[where_[key(layer, slot)]].run); }  // finish_reads() reports a failure
void KvStore::finish_reads() {
    if (runs_.empty()) return;
    const double t0 = now_s(); bool bad = false; submit();
    for (size_t i = 0; i < runs_.size();) {
        for (; i < asked_; i++) { const bool ok = land(i); bad |= !ok; for (int j = 0; j < runs_[i].n; j++) { auto& e = entries_[miss_[runs_[i].from + j]]; e.late = false; e.pins -= i < early_; if (!ok) { where_[e.key] = -1; e.key = -1; } } }
        if (asked_ < runs_.size()) ask();
    }
    runs_.clear(); miss_.clear(); done_.clear(); asked_ = early_ = 0;
    stats.wait_s += now_s() - t0; if (bad) throw std::runtime_error("reading attention memory from disk failed");
}
void KvStore::unpin(int layer, const int* slots, int n) { for (int i = 0; i < n; i++) entries_[where_[key(layer, slots[i])]].pins--; }

}  // namespace mk

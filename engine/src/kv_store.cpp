#include "kv_store.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace mk {

// Every block that is read goes through this, so it has to be much faster than decrypting: Fletcher's sums in 16 lanes, which become
// vector instructions. Whatever changes within 64 bytes changes them for certain; only the end, which mixes them, leaves a chance of 1 in 2^32.
uint32_t short_sum(const void* p, size_t n) {
    const auto* x = static_cast<const uint8_t*>(p); uint32_t a[16] = {}, b[16] = {}, w[16]; uint64_t h = 0x9e3779b97f4a7c15ull + n;
    const auto add = [&] { for (int i = 0; i < 16; i++) a[i] += w[i]; for (int i = 0; i < 16; i++) b[i] += a[i]; };
    for (; n >= sizeof w; x += sizeof w, n -= sizeof w) { std::memcpy(w, x, sizeof w); add(); }
    if (n) { std::memset(w, 0, sizeof w); std::memcpy(w, x, n); add(); }
    for (int i = 0; i < 16; i++) { h = (h ^ (uint64_t(a[i]) << 32 | b[i])) * 0xd6e8feb86659fd93ull; h ^= h >> 32; }
    return uint32_t(h);
}

KvStore::KvStore(int layers, int slots, size_t ram_blocks, const std::string& path, const Vault& v, int io_threads)
    : layers_(layers), slots_(slots), ram_(std::min(ram_blocks, size_t(layers) * slots) * kBlock),
      entries_(std::min(ram_blocks, size_t(layers) * slots)), where_(size_t(layers) * slots, -1), kv_units_(v, ".kv"), rec_units_(v, ".rec"), io_(512, path.empty() ? 0 : io_threads) {
    if (!path.empty()) { staging_.reset(size_t(4) << 20); file_.open_rw(path + ".kv", kOneWay); read_.open(path + ".kv", true); rec_.open_rw(path + ".rec"); sums_.assign(where_.size(), 0);
        for (size_t i = 0; i < ram_.n; i += kPage) ((volatile uint8_t*)ram_.p)[i] = 0;  // take the memory now, not as the conversation grows
    }
    else if (entries_.size() < size_t(layers) * slots) throw std::runtime_error("attention memory needs a file when it does not fit in RAM");
    else rec_ram_.reset(size_t(layers) * align_up(slots, kExtent) * sizeof(BlockRecord));
}
int64_t KvStore::move(const std::vector<int>& slots, int64_t len) {
    if (!on_disk()) return 0;
    if (place_.empty()) { place_.resize(slots_); std::iota(place_.begin(), place_.end(), 0); for (int i = 0; i < (int)align_up(slots_ / 8, kExtent); i++) spare_.push_back({slots_ + i, -1}); }
    int64_t least = 0; size_t n = 0; for (int v : slots) { const Spare s = spare_[n++]; least = std::max(least, s.since + 1); spare_.push_back({place_[v], len}); place_[v] = (int)s.place; }
    spare_.erase(spare_.begin(), spare_.begin() + n); return least;
}
void KvStore::set_places() {
    if ((extent_ != kExtent && extent_ != kOlderExtent) || place_.size() > (size_t)slots_ || place_.empty() != spare_.empty()) throw std::runtime_error("the conversation needs a larger context setting");
    if (!place_.empty()) for (int p = int(place_.size() + spare_.size()); (int)place_.size() < slots_;) place_.push_back(p++);
}
int KvStore::take(int64_t k) {
    for (size_t tries = 0; tries <= 2 * entries_.size(); tries++) {
        Entry& e = entries_[hand_]; const int i = (int)hand_; hand_ = hand_ + 1 == entries_.size() ? 0 : hand_ + 1;
        if (e.pins) continue;
        if (e.key >= 0 && (e.used || !on_disk())) { e.used = false; continue; }  // without a file there is always a free one
        if (e.key >= 0) where_[e.key] = -1;
        if (size_t(i) >= high_) { high_ = size_t(i) + 1; if (claim_) claim_(ram_.p + high_ * kBlock, false); }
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
        const uint64_t b = block(layer, slots[i]); int m = 1; while (i + m < n && block(layer, slots[i + m]) == b + m) m++;
        if (m == 1) write(layer, slots[i]);
        else {
            std::vector<uint8_t> v(size_t(m) * kBlock);
            for (int j = 0; j < m; j++) kv_units_.seal(b + j, ram_.p + size_t(where_[key(layer, slots[i + j])]) * kBlock, &v[size_t(j) * kBlock], kBlock);
            file_.write_at(v.data(), v.size(), b * kBlock);
        }
        i += m;
    }
    for (int i = 0; i < n; i++) entries_[where_[key(layer, slots[i])]].pins--;
}
void KvStore::write(int layer, int slot) {
    if (!file_.is_open()) return;
    alignas(kPage) uint8_t b[kBlock]; const uint64_t n = block(layer, slot); kv_units_.seal(n, held(layer, slot), b, kBlock); file_.write_at(b, kBlock, n * kBlock);
}
void KvStore::put_records(int layer, int slot, const BlockRecord* r, int n) {
    for (int i = 0, m; i < n; i += m) {
        const uint64_t b = block(layer, slot + i); m = 1; while (i + m < n && block(layer, slot + i + m) == b + m) m++;
        if (rec_.is_open()) {
            std::vector<uint8_t> v(m * record_); for (int j = 0; j < m; j++) { BlockRecord x = r[i + j]; x.own = short_sum(&x, offsetof(BlockRecord, own)); rec_units_.seal(b + j, &x, &v[j * record_], record_); }
            rec_.write_at(v.data(), v.size(), b * record_);
        }
        else std::memcpy(rec_ram_.p + b * sizeof *r, r + i, size_t(m) * sizeof *r);
    }
}
void KvStore::get_record(int layer, int slot, BlockRecord& r) const {
    const uint64_t b = block(layer, slot), o = b * record_; r = {}; if (rec_.is_open()) { rec_.read_at(&r, record_, o); rec_units_.open(b, &r, record_); } else std::memcpy(&r, rec_ram_.p + o, sizeof r);
}
void KvStore::get_extents(int from, int n, std::vector<uint8_t>& b) const {
    const uint64_t o = uint64_t(from) * layers_ * extent_ * record_, bytes = uint64_t(n) * layers_ * extent_ * record_; b.resize(bytes);
    if (!rec_.is_open()) { std::memcpy(b.data(), rec_ram_.p + o, bytes); return; }
    const uint64_t have = std::min(bytes, std::max(rec_.size(), o) - o); if (have) try { rec_.read_at(b.data(), have, o); } catch (const FileError& e) { std::fprintf(stderr, "%s\n", e.what()); throw Spoiled("the index of the attention memory cannot be read"); }
    std::memset(b.data() + have, 0, bytes - have);
}
void KvStore::open_extent(int from, int x, const std::vector<uint8_t>& b, BlockRecord* r) const {
    for (int i = 0; i < extent_; i++) { r[i] = {}; std::memcpy(&r[i], &b[(size_t(x) * extent_ + i) * record_], record_); if (rec_.is_open()) rec_units_.open((uint64_t(from) * layers_ + x) * extent_ + i, &r[i], record_); }
}
uint32_t KvStore::sum(int layer, int slot) {
    if (!on_disk() || !checked()) return 0;
    const int64_t k = key(layer, slot); return sums_[k] = short_sum(held(layer, slot), kBlock);
}
bool KvStore::trust(int layer, int slot, const BlockRecord& r) {
    if (!on_disk()) return true;
    if (!checked()) return !Units::empty(&r, kOlderRecord);  // as where the file ends too early
    sums_[key(layer, slot)] = r.sum; return r.own == short_sum(&r, offsetof(BlockRecord, own));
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
    stats.misses += miss.size(); std::sort(miss.begin(), miss.end(), [&](int a, int b) { return place(a) < place(b); });
    for (int v : miss) { const int w = take(key(layer, v)); entries_[w].late = true; miss_.push_back(w); ptr[v] = ram_.as<int8_t>() + size_t(w) * kBlock; }
    // Neighbouring blocks are fetched with one read.
    for (int i = 0; i < (int)miss.size(); i++) {
        const bool joins = runs_.size() > r0 && runs_.back().n < 16 && block(layer, miss[i]) == block(layer, miss[i - 1]) + 1 && (!at_once || (staged + 2) * kBlock <= staging_.n);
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
// Waits for one read, decrypts its blocks, compares them with their checksums and puts them in place. States: 0 under way, 1 read, 2 failed, 3 being decrypted, 4 in place.
bool KvStore::land(size_t i) {
    auto& d = done_[i]; Run& r = runs_[i]; io_.wait(d, 0); if (d.load(std::memory_order_acquire) == 2) return false;
    if (int is = 1; d.compare_exchange_strong(is, 3)) {
        bool right = true;
        for (int j = 0; j < r.n; j++) {
            const int w = miss_[r.from + j]; const int64_t k = entries_[w].key; uint8_t *at = r.at + size_t(j) * kBlock, *to = ram_.p + size_t(w) * kBlock;
            kv_units_.open(offset(k) / kBlock, at, kBlock); right &= !checked() || short_sum(at, kBlock) == sums_[k]; if (at != to) std::memcpy(to, at, kBlock);
        }
        d.store(right ? 4 : 2, std::memory_order_release);
    }
    else while (d.load(std::memory_order_acquire) == 3) std::this_thread::yield();
    return d.load(std::memory_order_acquire) == 4;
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
    stats.wait_s += now_s() - t0; if (bad) throw Spoiled("the attention memory on disk is damaged or cannot be read");
}
void KvStore::unpin(int layer, const int* slots, int n) { for (int i = 0; i < n; i++) entries_[where_[key(layer, slots[i])]].pins--; }

}  // namespace mk

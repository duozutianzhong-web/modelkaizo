#include "pc.h"
#include "../crypt.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace mk::vm {
using namespace std::string_literals;
namespace {
constexpr uint64_t kClock = 10000000, kPower = 0x100000, kCalendar = 0x101000, kPlic = 0x0c000000, kLine = 0x10000000, kVirtio = 0x10001000;  // kClock: ticks a second
constexpr uint32_t kLineIrq = 10, kCalendarIrq = 11, kLongest = 256;
constexpr char kMagic[8] = {'m', 'k', 'p', 'c', '0', '0', '0', '1'};
uint64_t ticks() { return uint64_t(std::chrono::duration_cast<std::chrono::duration<int64_t, std::ratio<1, kClock>>>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

struct Tree {  // a device tree in the form the kernel reads
    std::string s, names;
    void u32(uint32_t v) { for (int i = 3; i >= 0; i--) s += char(v >> (8 * i)); }
    void fill() { while (s.size() & 3) s += '\0'; }
    void open(const std::string& n) { u32(1); s += n; s += '\0'; fill(); }
    void close() { u32(2); }
    void raw(const char* name, const std::string& v) { u32(3); u32(uint32_t(v.size())); size_t at = names.find(std::string(name) + '\0'); if (at == std::string::npos || (at && names[at - 1])) { at = names.size(); names += name; names += '\0'; } u32(uint32_t(at)); s += v; fill(); }
    void text(const char* name, std::string v) { v += '\0'; raw(name, v); }
    void cells(const char* name, std::initializer_list<uint32_t> v) { Tree t; for (uint32_t c : v) t.u32(c); raw(name, t.s); }
    void place(uint64_t at, uint64_t n) { cells("reg", {uint32_t(at >> 32), uint32_t(at), uint32_t(n >> 32), uint32_t(n)}); }
    std::string done() {
        u32(9); const std::string body = std::move(s); s.clear(); const uint32_t at = 40 + 16;
        for (uint32_t v : {0xd00dfeedu, uint32_t(at + body.size() + names.size()), at, uint32_t(at + body.size()), 40u, 17u, 16u, 0u, uint32_t(names.size()), uint32_t(body.size()), 0u, 0u, 0u, 0u}) u32(v);
        return s + body + names;
    }
};
std::string hex(uint64_t v) { char b[20]; std::snprintf(b, sizeof b, "%llx", (unsigned long long)v); return b; }
}  // namespace

Pc::Pc(const Parts& p) : size_(p.ram & ~uint64_t((2 << 20) - 1)), ram_(static_cast<uint8_t*>(std::calloc(size_, 1))), cpu_(ram_, size_, *this), writable_(p.disk_writable), ports_(p.ports), began_(ticks()) {
    if (!ram_ || size_ < 32u << 20 || ports_.size() > 6) { std::free(ram_); throw std::runtime_error("the virtual PC does not get its memory"); }
    try {
        devices_[0].kind = kConsole; devices_[1].kind = p.disk.empty() ? kNone : kDisk; devices_[2].kind = p.net ? kNet : kNone; devices_[3].kind = kChance; line_[5] = 0x60;
        if (!p.disk.empty()) { if (writable_) disk_.open_rw(p.disk); else disk_.open(p.disk); }
        cpu_.mode = S; cpu_.medeleg = 0xb1ff; cpu_.mideleg = SSIP | STIP | SEIP; cpu_.clock = [this] { return now(); }; cpu_.firmware = [this] { firmware(); };
        if (p.kernel.empty()) return;  // load() follows
        File k; k.open(p.kernel); uint8_t head[64] = {}; k.read_at(head, sizeof head, 0); uint64_t offset, whole; std::memcpy(&offset, head + 8, 8); std::memcpy(&whole, head + 16, 8);
        if (std::memcmp(head + 56, "RSC\x05", 4)) throw std::runtime_error("this is no uncompressed kernel for RISC-V");
        const uint64_t table = kRam + size_ - (2 << 20); uint64_t initrd = table, end = table; uint8_t* to = ram(kRam + offset, std::max(whole, k.size())); if (!to || kRam + offset + std::max(whole, k.size()) > table) throw std::runtime_error("the kernel does not fit into the memory of the virtual PC");
        k.read_at(to, k.size(), 0);
        if (!p.initrd.empty()) { File i; i.open(p.initrd); if (i.size() > size_ / 2) throw std::runtime_error("the first files do not fit into the memory of the virtual PC"); initrd = (table - i.size()) & ~4095ull; end = initrd + i.size(); if (initrd < kRam + offset + whole) throw std::runtime_error("the first files do not fit into the memory of the virtual PC"); i.read_at(ram(initrd, i.size()), i.size(), 0); }
        const std::string t = tree(p, initrd, end); std::memcpy(ram(table, t.size()), t.data(), t.size()); cpu_.pc = kRam + offset; cpu_.x(10) = 0; cpu_.x(11) = table;
    } catch (...) { std::free(ram_); throw; }
}
Pc::~Pc() { std::free(ram_); }

std::string Pc::tree(const Parts& p, uint64_t initrd, uint64_t end) const {
    Tree t; t.open(""); t.cells("#address-cells", {2}); t.cells("#size-cells", {2}); t.text("compatible", "riscv-virtio"); t.text("model", "riscv-virtio,modelkaizo");
    t.open("chosen"); t.text("bootargs", p.words); t.text("stdout-path", "/soc/serial@10000000"); if (end > initrd) { t.cells("linux,initrd-start", {uint32_t(initrd >> 32), uint32_t(initrd)}); t.cells("linux,initrd-end", {uint32_t(end >> 32), uint32_t(end)}); }
    std::string seed(32, '\0'); random_bytes(reinterpret_cast<uint8_t*>(seed.data()), seed.size()); t.raw("rng-seed", seed); t.close();
    t.open("memory@80000000"); t.text("device_type", "memory"); t.place(kRam, size_); t.close();
    t.open("cpus"); t.cells("#address-cells", {1}); t.cells("#size-cells", {0}); t.cells("timebase-frequency", {uint32_t(kClock)});
    t.open("cpu@0"); t.text("device_type", "cpu"); t.cells("reg", {0}); t.text("status", "okay"); t.text("compatible", "riscv"); t.text("riscv,isa", "rv64imafdc_zicntr_zicsr_zifencei"); t.text("riscv,isa-base", "rv64i");
    t.text("riscv,isa-extensions", "i\0m\0a\0f\0d\0c\0zicntr\0zicsr\0zifencei"s); t.text("mmu-type", "riscv,sv39");
    t.open("interrupt-controller"); t.cells("#interrupt-cells", {1}); t.raw("interrupt-controller", {}); t.text("compatible", "riscv,cpu-intc"); t.cells("phandle", {1}); t.close(); t.close(); t.close();
    t.open("soc"); t.cells("#address-cells", {2}); t.cells("#size-cells", {2}); t.text("compatible", "simple-bus"); t.raw("ranges", {});
    t.open("plic@c000000"); t.cells("phandle", {2}); t.cells("riscv,ndev", {31}); t.place(kPlic, 0x600000); t.cells("interrupts-extended", {1, 11, 1, 9}); t.raw("interrupt-controller", {}); t.text("compatible", "sifive,plic-1.0.0\0riscv,plic0"s); t.cells("#address-cells", {0}); t.cells("#interrupt-cells", {1}); t.close();
    const auto device = [&](const std::string& name, uint64_t at, uint64_t n, const std::string& like, uint32_t irq) { t.open(name + "@" + hex(at)); t.text("compatible", like); t.place(at, n); if (irq) { t.cells("interrupts", {irq}); t.cells("interrupt-parent", {2}); } };
    for (uint32_t i = 0; i < 4; i++) if (devices_[i].kind) { device("virtio_mmio", kVirtio + i * 0x1000, 0x1000, "virtio,mmio", i + 1); t.close(); }
    device("serial", kLine, 0x100, "ns16550a", kLineIrq); t.cells("clock-frequency", {3686400}); t.close(); device("rtc", kCalendar, 0x1000, "google,goldfish-rtc", kCalendarIrq); t.close(); t.close(); t.close(); return t.done();
}

uint64_t Pc::now() const { return start_ + (ticks() - began_); }

// ---- the running and what comes from other threads

void Pc::post(Event e) { { std::lock_guard<std::mutex> l(m_); posted_.push_back(std::move(e)); news_ = true; } came_.notify_one(); }
bool Pc::events() {
    std::deque<Event> all; { std::lock_guard<std::mutex> l(m_); all.swap(posted_); news_ = false; }
    for (Event& e : all) switch (e.kind) {
        case 0: if (e.port == kSerial) serial_in_ += e.bytes; else if (e.port >= 0 && size_t(e.port) <= ports_.size()) typed_[e.port].push_back(std::move(e.bytes)); break;
        case 1: if (devices_[2].kind && frames_.size() < 512) frames_.push_back(std::move(e.bytes)); break;  // more than it can take is lost, as on a wire
        case 2: ended_ = 2; break;
        default: e.f(); break;
    }
    deliver(); lines(); return !all.empty();
}
bool Pc::run() {
    ended_ = 0; lines();
    while (!ended_) {
        if (news_) { events(); if (ended_) break; }
        if (now() >= timer_) cpu_.raise(STIP, true);
        cpu_.run(20000);
        if (!cpu_.waits() || cpu_.wanted() || ended_) continue;
        const uint64_t t = now(); if (t >= timer_) continue;
        std::unique_lock<std::mutex> l(m_); const auto some = [this] { return news_.load(); };
        if (timer_ == ~0ull) came_.wait(l, some); else came_.wait_for(l, std::chrono::duration<double>(std::min(double(timer_ - t) / double(kClock), 3600.0)), some);
    }
    return ended_ == 1;
}

// ---- what a firmware answers: the SBI, version 2.0

void Pc::firmware() {
    const uint64_t ext = cpu_.x(17), f = cpu_.x(16), a = cpu_.x(10), b = cpu_.x(11), c = cpu_.x(12); int64_t error = 0; uint64_t value = 0; constexpr int64_t kUnknown = -2, kWrong = -3, kThere = -6;
    switch (ext) {
        case 0x10: switch (f) { case 0: value = 2 << 24; break; case 1: value = 0x6d6b; break; case 2: value = 1; break; case 3: for (uint64_t e : {0x10ull, 0x54494d45ull, 0x735049ull, 0x52464e43ull, 0x48534dull, 0x53525354ull, 0x4442434eull}) value |= a == e; break; case 4: case 5: case 6: break; default: error = kUnknown; } break;
        case 0x54494d45: if (f) error = kUnknown; else { timer_ = a; cpu_.raise(STIP, now() >= timer_); } break;
        case 0x735049: if (f) error = kUnknown; else if (b == ~0ull || (!b && (a & 1))) cpu_.raise(SSIP, true); break;
        case 0x52464e43: if (f > 2) error = kUnknown; else if (f) cpu_.fence(); break;
        case 0x48534d: if (f == 0) error = a ? kWrong : kThere; else if (f == 2) error = a ? kWrong : 0; else error = kUnknown; break;
        case 0x53525354: if (f) error = kUnknown; else { ended_ = 1; cpu_.soon(); } break;
        case 0x4442434e:
            if (f == 0) { if (const uint8_t* p = c ? nullptr : ram(b, a)) { if (said && a) said(kSerial, p, a); value = a; } else error = kWrong; }
            else if (f == 1) { if (uint8_t* p = c ? nullptr : ram(b, a)) { value = std::min<uint64_t>(a, serial_in_.size()); std::memcpy(p, serial_in_.data(), value); cpu_.wrote(b, value); serial_in_.erase(0, value); } else error = kWrong; }
            else if (f == 2) { const uint8_t v = uint8_t(a); if (said) said(kSerial, &v, 1); } else error = kUnknown;
            break;
        default: error = kUnknown; break;
    }
    cpu_.x(10) = uint64_t(error); cpu_.x(11) = value;
}

// ---- addresses that are no memory

bool Pc::load(uint64_t at, int bytes, uint64_t& v) {
    if (at >= kVirtio && at < kVirtio + 0x4000) {
        Device& d = devices_[(at - kVirtio) >> 12]; const uint32_t r = uint32_t(at & 0xfff);
        if (r < 0x100) { v = read(d, r); return bytes == 4; }
        uint8_t c[64 + 8] = {}; config(d, c); v = 0; if (r - 0x100 < 64) std::memcpy(&v, c + (r - 0x100), bytes); return true;
    }
    if (at >= kPlic && at < kPlic + 0x600000) { v = plic(uint32_t(at - kPlic), false, 0); return bytes == 4; }
    if (at >= kLine && at < kLine + 8) { v = serial(uint32_t(at - kLine), false, 0); return true; }
    if (at >= kCalendar && at < kCalendar + 0x1000) {  // nanoseconds since 1970; reading the lower half holds the upper one
        const uint64_t t = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); v = at == kCalendar ? uint32_t(t) : at == kCalendar + 4 ? t >> 32 : 0; return true;
    }
    return false;
}
bool Pc::store(uint64_t at, int bytes, uint64_t v) {
    if (at >= kVirtio && at < kVirtio + 0x4000) { const uint32_t r = uint32_t(at & 0xfff); if (r < 0x100) { if (bytes != 4) return false; write(devices_[(at - kVirtio) >> 12], r, uint32_t(v)); lines(); } return true; }
    if (at >= kPlic && at < kPlic + 0x600000) { plic(uint32_t(at - kPlic), true, uint32_t(v)); lines(); return bytes == 4; }
    if (at >= kLine && at < kLine + 8) { serial(uint32_t(at - kLine), true, uint8_t(v)); lines(); return true; }
    if (at == kPower) { if ((v & 0xffff) == 0x5555 || (v & 0xffff) == 0x7777 || (v & 0xffff) == 0x3333) { ended_ = 1; cpu_.soon(); } return true; }
    return at >= kCalendar && at < kCalendar + 0x1000;
}

// Which interrupt is next for the kernel; every one stays up as long as its device holds it, except while it is being answered.
uint32_t Pc::claim(bool taking) {
    uint32_t up = 0; for (uint32_t i = 0; i < 4; i++) if (devices_[i].irq) up |= 2u << i;
    if (((line_[1] & 1) && !serial_in_.empty()) || ((line_[1] & 2) && !empty_told_)) up |= 1u << kLineIrq;
    uint32_t best = 0; for (uint32_t i = 1; i < 32; i++) if ((up & ~claimed_ & enabled_[1]) >> i & 1 && priority_[i] > threshold_[1] && priority_[i] > (best ? priority_[best] : 0)) best = i;
    if (taking && best) claimed_ |= 1u << best;
    return best;
}
void Pc::lines() { const bool on = claim(false); cpu_.raise(SEIP, on); if (on) cpu_.soon(); }
uint32_t Pc::plic(uint32_t at, bool write, uint32_t v) {
    if (at < 0x80) { if (write) priority_[at / 4] = v & 7; return priority_[at / 4]; }
    if (at == 0x2000 || at == 0x2080) { uint32_t& e = enabled_[at >> 7 & 1]; if (write) e = v; return e; }
    if (at == 0x200000 || at == 0x201000) { uint32_t& t = threshold_[at >> 12 & 1]; if (write) t = v & 7; return t; }
    if (at == 0x201004) { if (write) { if (v < 32) claimed_ &= ~(1u << v); return 0; } const uint32_t n = claim(true); lines(); return n; }
    return 0;
}

// A serial line as PCs have it (16550), as far as a kernel needs it.
uint8_t Pc::serial(uint32_t at, bool write, uint8_t v) {
    const bool speed = line_[3] & 0x80;
    if (write) {
        if (at == 0 && !speed) { if (said) said(kSerial, &v, 1); empty_told_ = 0; } else if (at == 1 && !speed) { if ((v & 2) && !(line_[1] & 2)) empty_told_ = 0; line_[1] = v & 15; } else if (at == 3 || at == 4 || at == 7) line_[at] = v; else if (at == 2) line_[2] = v;
        return 0;
    }
    switch (at) {
        case 0: { if (speed || serial_in_.empty()) return 0; const uint8_t c = uint8_t(serial_in_[0]); serial_in_.erase(0, 1); lines(); return c; }
        case 1: return speed ? 0 : line_[1];
        case 2: { const uint8_t fifo = line_[2] & 1 ? 0xc0 : 0; if ((line_[1] & 1) && !serial_in_.empty()) return fifo | 4; if ((line_[1] & 2) && !empty_told_) { empty_told_ = 1; lines(); return fifo | 2; } return fifo | 1; }
        case 5: return uint8_t(0x60 | !serial_in_.empty());
        case 6: return 0xb0;
        default: return line_[at];
    }
}

// ---- virtio

uint64_t Pc::offers(const Device& d) const { const uint64_t v1 = 1ull << 32; switch (d.kind) { case kNet: return v1 | 1 << 5 | 1 << 16; case kDisk: return v1 | 1 << 2 | 1 << 6 | 1 << 9 | (writable_ ? 0 : 1 << 5); case kConsole: return v1 | 1 << 1; default: return v1; } }
void Pc::config(const Device& d, uint8_t* c) const {
    if (d.kind == kNet) { std::memcpy(c, mac_, 6); c[6] = 1; }
    if (d.kind == kDisk) { const uint64_t n = disk_.size() / 512; const uint32_t most = kLongest - 2, block = 512; std::memcpy(c, &n, 8); std::memcpy(c + 12, &most, 4); std::memcpy(c + 20, &block, 4); }
    if (d.kind == kConsole) { const uint32_t n = uint32_t(ports_.size() + 1); std::memcpy(c + 4, &n, 4); }
}
uint32_t Pc::read(Device& d, uint32_t at) {
    const Queue& q = d.q[d.queue % kQueues];
    switch (at) {
        case 0x00: return 0x74726976;
        case 0x04: return 2;
        case 0x08: return d.kind;
        case 0x0c: return 0x4b4d;
        case 0x10: return d.ours < 2 ? uint32_t(offers(d) >> (32 * d.ours)) : 0;
        case 0x34: return d.queue < (d.kind == kConsole ? 4 + 2 * uint32_t(ports_.size()) : d.kind == kNet ? 2u : 1u) ? kLongest : 0;
        case 0x44: return q.ready;
        case 0x60: return d.irq;
        case 0x70: return d.status;
        default: return 0;
    }
}
void Pc::write(Device& d, uint32_t at, uint32_t v) {
    Queue& q = d.q[d.queue % kQueues]; const auto low = [&](uint64_t& a) { a = (a & ~0xffffffffull) | v; }; const auto high = [&](uint64_t& a) { a = (a & 0xffffffffull) | uint64_t(v) << 32; };
    switch (at) {
        case 0x14: d.ours = v; break;
        case 0x20: if (d.their < 2) d.agreed = (d.agreed & ~(0xffffffffull << (32 * d.their))) | uint64_t(v) << (32 * d.their); break;
        case 0x24: d.their = v; break;
        case 0x30: d.queue = v; break;
        case 0x38: q.size = v <= kLongest && v && !(v & (v - 1)) ? v : 0; break;
        case 0x44: q.ready = v & 1 && q.size; if (q.ready) q.seen = q.done = 0; break;
        case 0x50: if (v < kQueues) notified(d, int(v)); break;
        case 0x64: d.irq &= ~v; break;
        case 0x70: d.status = v; if (!v) { const uint32_t kind = d.kind; d = Device{}; d.kind = kind; if (kind == kConsole) { controls_.clear(); std::memset(open_, 0, sizeof open_); } } else if (v & 4) deliver(); break;
        case 0x80: low(q.table); break;
        case 0x84: high(q.table); break;
        case 0x90: low(q.offered); break;
        case 0x94: high(q.offered); break;
        case 0xa0: low(q.used); break;
        case 0xa4: high(q.used); break;
        default: break;
    }
}
// The next chain of buffers the guest offers in a queue. What points outside of its memory is left out.
bool Pc::take(Device& d, int queue, uint16_t& head, std::vector<Piece>& chain) {
    Queue& q = d.q[queue]; chain.clear(); if (!q.ready || !(d.status & 4)) return false;
    const uint8_t *offered = ram(q.offered, 4 + 2 * q.size), *table = ram(q.table, 16 * q.size); if (!offered || !table) return false;
    uint16_t next; std::memcpy(&next, offered + 2, 2); if (next == q.seen) return false;
    std::memcpy(&head, offered + 4 + 2 * (q.seen % q.size), 2); q.seen++; uint16_t i = head;
    for (uint32_t n = 0; n < q.size && i < q.size; n++) {
        uint64_t at; uint32_t len; uint16_t flags; std::memcpy(&at, table + 16 * i, 8); std::memcpy(&len, table + 16 * i + 8, 4); std::memcpy(&flags, table + 16 * i + 12, 2); std::memcpy(&i, table + 16 * i + 14, 2);
        if (uint8_t* p = ram(at, len)) chain.push_back({p, len, at, bool(flags & 2)});
        if (!(flags & 1)) break;
    }
    return true;
}
void Pc::give(Device& d, int queue, uint16_t head, uint32_t written) {
    Queue& q = d.q[queue]; uint8_t* u = ram(q.used, 4 + 8 * q.size); if (!u) return;
    const uint32_t e[2] = {head, written}; std::memcpy(u + 4 + 8 * (q.done % q.size), e, 8); q.done++; std::memcpy(u + 2, &q.done, 2); d.irq |= 1;
}
// Bytes into the buffers of the guest. True: a part was taken away from them, of a whole all.
bool Pc::fill(Device& d, int queue, std::string& bytes, bool whole) {
    uint16_t head; std::vector<Piece> c; if (!take(d, queue, head, c)) return false;
    size_t at = 0; for (const Piece& p : c) if (p.ours && at < bytes.size()) { const size_t n = std::min<size_t>(p.n, bytes.size() - at); std::memcpy(p.p, bytes.data() + at, n); cpu_.wrote(p.at, n); at += n; }
    give(d, queue, head, uint32_t(at)); bytes.erase(0, whole ? bytes.size() : at); return true;
}
void Pc::control(uint32_t id, uint16_t event, uint16_t value, const std::string& name) { std::string s(8, '\0'); std::memcpy(s.data(), &id, 4); std::memcpy(s.data() + 4, &event, 2); std::memcpy(s.data() + 6, &value, 2); controls_.push_back(s + name); }
void Pc::deliver() {  // what waits for buffers of the guest
    Device &c = devices_[0], &n = devices_[2];
    while (!controls_.empty() && fill(c, 2, controls_.front(), true)) controls_.pop_front();
    for (int p = 0; p <= int(ports_.size()); p++) while (open_[p] && !typed_[p].empty()) { std::string& s = typed_[p].front(); if (!s.empty() && !fill(c, p ? 2 + 2 * p : 0, s, false)) break; if (s.empty()) typed_[p].pop_front(); }
    while (!frames_.empty()) { std::string f = std::string(12, '\0') + frames_.front(); f[10] = 1; if (!fill(n, 0, f, true)) break; frames_.pop_front(); }
}
void Pc::notified(Device& d, int queue) {
    uint16_t head; std::vector<Piece> c;
    if (d.kind == kDisk && !queue) disk(d);
    else if (d.kind == kChance && !queue) while (take(d, 0, head, c)) { uint32_t n = 0; for (const Piece& p : c) if (p.ours) { random_bytes(p.p, p.n); cpu_.wrote(p.at, p.n); n += p.n; } give(d, 0, head, n); }
    else if (d.kind == kNet && queue == 1) while (take(d, 1, head, c)) { std::string f; for (const Piece& p : c) if (!p.ours && f.size() < 70000) f.append(reinterpret_cast<char*>(p.p), p.n); if (sent && f.size() > 12) sent(reinterpret_cast<const uint8_t*>(f.data()) + 12, f.size() - 12); give(d, 1, head, 0); }
    else if (d.kind == kConsole && queue == 3) while (take(d, 3, head, c)) {
        std::string m; for (const Piece& p : c) if (!p.ours && m.size() < 64) m.append(reinterpret_cast<char*>(p.p), std::min<uint32_t>(p.n, 64));
        give(d, 3, head, 0); if (m.size() < 8) continue;
        uint32_t id; uint16_t event, value; std::memcpy(&id, m.data(), 4); std::memcpy(&event, m.data() + 4, 2); std::memcpy(&value, m.data() + 6, 2); const uint32_t all = uint32_t(ports_.size() + 1);
        if (event == 0 && value) for (uint32_t i = 0; i < all; i++) control(i, 1, 1);
        if (event == 3 && value && id < all) { if (!id) control(0, 4, 1), open_[0] = 1; else control(id, 7, 1, ports_[id - 1]); control(id, 6, 1); }
        if (event == 6 && id < all && id) open_[id] = value != 0;
        deliver();
    }
    else if (d.kind == kConsole && (queue & 1)) { const int port = queue == 1 ? 0 : (queue - 3) / 2; while (take(d, queue, head, c)) { for (const Piece& p : c) if (!p.ours && said && p.n) said(port, p.p, p.n); give(d, queue, head, 0); } }
    else if (d.kind) deliver();
}
void Pc::disk(Device& d) {
    uint16_t head; std::vector<Piece> c;
    while (take(d, 0, head, c)) {
        uint32_t done = 0; uint8_t status = 0;
        if (c.size() >= 2 && c[0].n >= 16 && !c[0].ours && c.back().ours && c.back().n) {
            uint32_t what; uint64_t at; std::memcpy(&what, c[0].p, 4); std::memcpy(&at, c[0].p + 8, 8); const uint64_t size = disk_.size() & ~511ull; at = at < size / 512 ? at * 512 : size;
            try {
                for (size_t i = 1; i + 1 < c.size() && !status; i++) {
                    if (what == 8) { if (c[i].ours) { char id[20] = "modelkaizo"; std::memcpy(c[i].p, id, std::min<uint32_t>(c[i].n, 20)); done += std::min<uint32_t>(c[i].n, 20); } continue; }
                    if (what > 1 || c[i].n > size - at || c[i].ours == (what == 1) || (what == 1 && !writable_)) { status = 1; break; }
                    if (what) disk_.write_at(c[i].p, c[i].n, at); else { disk_.read_at(c[i].p, c[i].n, at); cpu_.wrote(c[i].at, c[i].n); done += c[i].n; }
                    at += c[i].n;
                }
                if (what == 4) { if (writable_) disk_.sync(); } else if (what > 1 && what != 8) status = 2;
            } catch (const std::exception&) { status = 1; }
            *c.back().p = status; cpu_.wrote(c.back().at, 1); done++;
        }
        give(d, 0, head, done);
    }
}

// ---- the whole state in a file: what it is, the devices, the processor, then every page of the memory that is not empty

template <class F> void Pc::state(F&& f) {
    f(&timer_, sizeof timer_); f(&start_, sizeof start_); f(devices_, sizeof devices_); f(priority_, sizeof priority_); f(enabled_, sizeof enabled_); f(threshold_, sizeof threshold_); f(&claimed_, sizeof claimed_); f(line_, sizeof line_); f(&empty_told_, 1); f(open_, sizeof open_);
    cpu_.state(f);
}
void Pc::save(const std::string& file) {
    File out; out.create(file); std::string head(kMagic, 8); start_ = now(); began_ = ticks(); const auto put = [&](const void* p, size_t n) { head.append(static_cast<const char*>(p), n); };
    put(&size_, 8); state(put); std::vector<uint32_t> full; static const uint8_t none[4096] = {}; for (uint64_t p = 0; p < size_ >> 12; p++) if (std::memcmp(ram_ + (p << 12), none, 4096)) full.push_back(uint32_t(p));
    const uint64_t n = full.size(); put(&n, 8); put(full.data(), 4 * n); head.resize((head.size() + 4095) & ~size_t(4095)); out.write_at(head.data(), head.size(), 0);
    for (size_t i = 0; i < n;) { size_t k = 1; while (i + k < n && full[i + k] == full[i] + k) k++; out.write_at(ram_ + (uint64_t(full[i]) << 12), k << 12, head.size() + (uint64_t(i) << 12)); i += k; }
    out.sync();
}
void Pc::load(const std::string& file) {
    File in; in.open(file); uint64_t at = 0; const auto bad = [] { throw std::runtime_error("this saved state is of another virtual PC"); }; const auto get = [&](void* p, size_t n) { if (in.size() < at + n) bad(); in.read_at(p, n, at); at += n; };
    char magic[8]; uint64_t size, n; uint32_t kinds[4]; for (int i = 0; i < 4; i++) kinds[i] = devices_[i].kind;
    get(magic, 8); get(&size, 8); if (std::memcmp(magic, kMagic, 8) || size != size_) bad();
    state(get); for (int i = 0; i < 4; i++) if (devices_[i].kind != kinds[i]) bad();
    get(&n, 8); if (n > size_ >> 12) bad(); std::vector<uint32_t> full(n); if (n) get(full.data(), 4 * n); at = (at + 4095) & ~4095ull; if (in.size() < at + (n << 12)) bad();
    for (uint32_t p : full) if (p >= size_ >> 12) bad();
    for (size_t i = 0; i < n;) { size_t k = 1; while (i + k < n && full[i + k] == full[i] + k) k++; in.read_at(ram_ + (uint64_t(full[i]) << 12), k << 12, at + (uint64_t(i) << 12)); i += k; }
    began_ = ticks(); cpu_.forget();
}

// ---- the child process

int machine_command(const std::function<std::string(const char*, const char*)>& option) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    const bool plain = option("plain", "") == "1";  // for a person at a terminal: the console alone, without frames
    const auto tell = [plain](char kind, const void* p, size_t n, int port = -1) {
        if (plain) { if (kind == 'C') std::fwrite(p, 1, n, stdout); else if (kind == 'E') std::fprintf(stderr, "\n%.*s\n", int(n), static_cast<const char*>(p)); std::fflush(stdout); return; }
        const uint32_t all = uint32_t(n + (port >= 0)); const uint8_t head[6] = {uint8_t(kind), uint8_t(all), uint8_t(all >> 8), uint8_t(all >> 16), uint8_t(all >> 24), uint8_t(port)};
        std::fwrite(head, 1, port >= 0 ? 6 : 5, stdout); if (n) std::fwrite(p, 1, n, stdout); std::fflush(stdout);
    };
    const auto end = [&](const std::string& why, int code) { tell('E', why.data(), why.size()); std::_Exit(code); };  // the thread that reads is not waited for
    try {
        Parts p; p.ram = std::strtoull(option("ram", "256").c_str(), nullptr, 10) << 20; p.kernel = option("kernel", ""); p.initrd = option("initrd", ""); p.disk = option("disk", ""); p.words = option("words", p.words.c_str());
        p.disk_writable = option("disk-write", "") == "1"; p.net = option("net", "") == "1"; std::string names = option("ports", "modelkaizo"); while (!names.empty()) { const size_t c = names.find(','); p.ports.push_back(names.substr(0, c)); names = c == std::string::npos ? "" : names.substr(c + 1); }
        const std::string from = option("load", ""), to = option("save", ""); if (from.empty() == p.kernel.empty()) throw std::runtime_error("usage: modelkaizo machine --kernel IMAGE | --load STATE  [--initrd F] [--disk F] [--disk-write 1] [--net 1] [--ram MB] [--words \"...\"] [--ports A,B] [--save STATE] [--plain 1]");
        static Pc* pc = new Pc(p); if (!from.empty()) pc->load(from);
        pc->said = [&](int port, const uint8_t* b, size_t n) { tell('C', b, n, port); }; pc->sent = [&](const uint8_t* b, size_t n) { tell('N', b, n); }; tell('R', nullptr, 0);
        std::thread([plain, to, &tell, serial = p.words.find("ttyS0") != std::string::npos] {
            const auto get = [](void* b, size_t n) { return std::fread(b, 1, n, stdin) == n; };
            if (plain) { for (int c; (c = std::getchar()) != EOF;) pc->type(serial ? kSerial : 0, std::string(1, char(c))); return; }
            for (uint8_t h[5]; get(h, 5);) {
                const uint32_t n = h[1] | h[2] << 8 | h[3] << 16 | uint32_t(h[4]) << 24; if (n > 64u << 20) break;
                std::string b(n, '\0'); if (n && !get(b.data(), n)) break;
                if (h[0] == 'C' && n) pc->type(uint8_t(b[0]), b.substr(1)); else if (h[0] == 'N') pc->receive(std::move(b)); else if (h[0] == 'Q') break;
                else if (h[0] == 'S' && !to.empty()) pc->at_rest([to, &tell] { pc->save(to); tell('R', nullptr, 0); });
            }
            pc->stop();
        }).detach();
        end(pc->run() ? "off" : "stopped", 0);
    } catch (const std::exception& e) { end(e.what(), 1); }
    return 1;
}

}  // namespace mk::vm

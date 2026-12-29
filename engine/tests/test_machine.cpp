// The virtual PC. The processor: riscv-tests, interpreted and translated side by side. The wall around the guest: hostile guests that write nonsense into
// every device, page table and call of the firmware, or run random bytes. No access outside of their memory (tests/sanitize.sh sees it), no hang, no growth.
//   test_machine [ROUNDS [SEED]]
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <thread>

#include "machine/pc.h"

using namespace mk; using namespace mk::vm;
static int bad = 0;
static void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); std::fflush(stdout); bad += !ok; }
static std::string read_all(const std::string& p) { File f; f.open(p); std::string s(f.size(), '\0'); if (!s.empty()) f.read_at(s.data(), s.size(), 0); return s; }
static void write_all(const std::string& p, const std::string& s) { File f; f.create(p); f.write_at(s.data(), s.size(), 0); }

struct Nothing : Bus { bool load(uint64_t, int, uint64_t&) override { return false; } bool store(uint64_t, int, uint64_t) override { return false; } };
static void processor(const std::string& file, int least) {
    const std::string all = read_all(std::string(TESTS) + "/machine/" + file); int n = 0; std::string wrong, apart;
    for (size_t at = 0; at < all.size(); n++) {
        const std::string name = all.substr(at + 1, uint8_t(all[at])); at += 1 + name.size(); uint32_t v[3]; std::memcpy(v, &all[at], 12); at += 12;
        const uint64_t size = 1 << 20; std::vector<uint8_t> ram[2] = {std::vector<uint8_t>(size), std::vector<uint8_t>(size)}; size_t to = 0;
        for (const size_t end = at + v[2]; at < end;) { uint16_t run[2]; std::memcpy(run, &all[at], 4); at += 4; to += run[0]; for (auto& r : ram) std::memcpy(&r[to], &all[at], run[1]); to += run[1]; at += run[1]; }
        Nothing none; Cpu a(ram[0].data(), size, none), b(ram[1].data(), size, none); a.hot = 0; b.hot = 1; a.pc = b.pc = v[0]; uint64_t r = 0; bool same = true;
        for (int i = 0; i < 20000 && !r && same; i++) {
            std::string s[2]; int k = 0; for (Cpu* c : {&a, &b}) { c->run(200); c->state([&](void* p, size_t m) { s[k].append(static_cast<char*>(p), m); }); k++; }
            same = s[0] == s[1]; std::memcpy(&r, &ram[0][v[1] - kRam], 8);
        }
        if (r != 1) wrong += " " + name;
        if (!same || ram[0] != ram[1]) apart += " " + name;
    }
    check(n >= least && wrong.empty(), file + ": " + std::to_string(n) + " programs" + wrong); check(apart.empty(), "translated the same as interpreted, state by state" + apart);
}

// Programs of random instructions with random numbers in all registers, in a loop of 60 rounds that forgets nothing: interpreted and translated they have to come to the same.
static void random_programs(int rounds, uint64_t seed) {
    constexpr int kAt = 9, kCount = 31; const uint64_t size = 1 << 20, data = kRam + 0x10000; std::vector<uint8_t> ram[2] = {std::vector<uint8_t>(size), std::vector<uint8_t>(size)}; int wrong = 0;
    for (int round = 0; round < rounds; round++) {
        std::mt19937_64 g(seed + uint64_t(round)); std::vector<uint32_t> p;
        const auto any = [&] { return uint32_t(g() % 2 ? 10 + g() % 4 : g() % 32); };  // often the same few, which the translator holds in registers
        const auto to = [&] { uint32_t r; do r = any(); while (r == kAt || r == kCount); return r; };  // the two that carry the loop stay
        const auto pick = [&](std::initializer_list<uint32_t> l) { return l.begin()[g() % l.size()]; };
        const auto word = [](uint32_t f7, uint32_t b, uint32_t a, uint32_t f3, uint32_t d, uint32_t op) { return f7 << 25 | b << 20 | a << 15 | f3 << 12 | d << 7 | op; };
        const auto number = [&]() -> uint64_t {
            switch (g() % 9) { case 0: return g() % 16; case 1: return ~(g() % 16); case 2: return 1ull << (g() % 64); case 3: return uint64_t(int64_t(int32_t(g()))); case 4: return pick({0x7ff00000, 0x80000000, 0x7ff80000, 0x7ff00001}) * (1ull << 32);
                case 5: { const float f = float(int(g() % 1000) - 500) / 8; uint32_t u; std::memcpy(&u, &f, 4); return 0xffffffffull << 32 | u; } case 6: { const double d = double(int(g() % 1000) - 500) / 7; uint64_t u; std::memcpy(&u, &d, 8); return u; } default: return g(); }
        };
        for (int i = 0; i < 16; i++) { p.push_back(word(0, uint32_t(i), kAt, 3, uint32_t(i) + 1 == kAt ? 20 : uint32_t(i) + 1, 0x03)); }  // what is loaded at first differs from round to round of the loop, as the program writes there
        for (const size_t n = p.size() + 20 + g() % 150; p.size() < n;) {
            const uint32_t f3 = uint32_t(g() % 8), im = uint32_t(g() % 2048), d = uint32_t(g() % 2), rm = g() % 4 ? 7 : uint32_t(g() % 5);
            switch (g() % 12) {
                case 0: case 1: p.push_back(word((f3 == 0 || f3 == 5) && g() % 2 ? 32 : 0, any(), any(), f3, to(), 0x33)); break;
                case 2: p.push_back(word(1, any(), any(), f3, to(), 0x33)); break;
                case 3: { const uint32_t f = pick({0, 1, 5}); p.push_back(word(f != 1 && g() % 2 ? 32 : 0, any(), any(), f, to(), 0x3b)); p.push_back(word(1, any(), any(), pick({0, 4, 5, 6, 7}), to(), 0x3b)); break; }
                case 4: p.push_back(word(0, 0, any(), pick({0, 2, 3, 4, 6, 7}), to(), 0x13) | uint32_t(g() % 3 ? g() % 4096 : g() % 8) << 20); break;
                case 5: { const bool w = g() % 2, left = g() % 2; p.push_back(word(0, 0, any(), left ? 1 : 5, to(), w ? 0x1b : 0x13) | ((left || g() % 2 ? 0 : 0x400) | uint32_t(g() % (w ? 32 : 64))) << 20); p.push_back(word(0, 0, any(), 0, to(), 0x1b) | im << 20); break; }
                case 6: p.push_back((uint32_t(g()) & 0xfffff000) | to() << 7 | (g() % 2 ? 0x37 : 0x17)); break;
                case 7: p.push_back(word(im >> 5, im & 31, kAt, f3 % 7, to(), 0x03)); break;
                case 8: p.push_back(word(im >> 5, any(), kAt, f3 % 4, im & 31, 0x23)); break;
                case 9: { const uint32_t skip = uint32_t(1 + g() % 6) * 4; p.push_back(word(0, any(), any(), pick({0, 1, 4, 5, 6, 7}), skip, 0x63)); break; }
                case 10: switch (g() % 9) {
                    case 0: case 1: p.push_back(word(pick({0, 4, 8, 12}) | d, any(), any(), rm, any(), 0x53)); break;
                    case 2: p.push_back(word(44 | d, 0, any(), rm, any(), 0x53)); break;
                    case 3: { const uint32_t a = any(); p.push_back(word(16 | d, g() % 2 ? a : any(), a, uint32_t(g() % 3), any(), 0x53)); p.push_back(word(20 | d, any(), any(), uint32_t(g() % 2), any(), 0x53)); break; }
                    case 4: p.push_back(word(80 | d, any(), any(), uint32_t(g() % 3), to(), 0x53)); break;
                    case 5: p.push_back(word(96 | d, uint32_t(g() % 4), any(), rm, to(), 0x53)); break;
                    case 6: p.push_back(word(104 | d, uint32_t(g() % 4), any(), rm, any(), 0x53)); break;
                    case 7: p.push_back(word(112 | d, 0, any(), uint32_t(g() % 2), to(), 0x53)); p.push_back(word(120 | d, 0, any(), 0, any(), 0x53)); break;
                    default: p.push_back(word(any() << 2 | d, any(), any(), rm, any(), uint32_t(0x43 + 4 * (g() % 4)))); break;
                } break;
                default: if (g() % 2) p.push_back(word(im >> 5, im & 31, kAt, 2 + d, any(), 0x07)); else p.push_back(word(im >> 5, any(), kAt, 2 + d, im & 31, 0x27)); if (g() % 4 == 0) p.push_back(word(pick({0, 1, 4, 8, 12, 16, 20, 24, 28}) << 2, any(), kAt, 2 + d, to(), 0x2f)); break;
            }
        }
        for (int i = 0; i < 7; i++) p.push_back(0x13);  // where the last jumps lead
        p.push_back(0xffff8f93); p.push_back(0x000f8463); const uint32_t back = uint32_t(-int32_t(p.size() * 4)); p.push_back((back >> 20 & 1) << 31 | (back >> 1 & 1023) << 21 | (back >> 11 & 1) << 20 | (back >> 12 & 255) << 12 | 0x6f); p.push_back(0x6f);
        // In front: floats on, the rounding, the 32 numbers for the floats
        std::vector<uint32_t> start = {0x000062b7, 0x3002a073}; for (uint32_t i = 0; i < 32; i++) start.push_back(word(0x40 | i >> 2, (i & 3) << 3, kAt, 3, i, 0x07)); start.push_back(0x00205073 | uint32_t(g() % 6 ? 0 : g() % 5) << 15);
        const uint64_t base = kRam + (g() % 2 ? 0 : 4096 - 4 * (g() % 60)); std::vector<uint64_t> numbers(1024); for (auto& n : numbers) n = number();
        uint64_t x[32]; for (auto& v : x) v = number(); x[0] = 0; x[kAt] = data + (round % 3 ? uint64_t(round % 7) : 0); x[kCount] = 60; std::string s[2]; Nothing none; std::unique_ptr<Cpu> c[2];
        for (int k = 0; k < 2; k++) {
            std::fill(ram[k].begin(), ram[k].end(), uint8_t(0)); uint8_t* to_ = &ram[k][base - kRam]; std::memcpy(to_, start.data(), start.size() * 4); std::memcpy(to_ + start.size() * 4, p.data(), p.size() * 4); std::memcpy(&ram[k][data - kRam], numbers.data(), 8192);
            c[k] = std::make_unique<Cpu>(ram[k].data(), size, none); c[k]->pc = base; c[k]->hot = uint32_t(k); for (int i = 1; i < 32; i++) c[k]->x(i) = x[i];
        }
        bool same = true; for (int i = 0; i < 150 && same; i++) { for (int k = 0; k < 2; k++) { c[k]->run(250); s[k].clear(); c[k]->state([&](void* q, size_t m) { s[k].append(static_cast<char*>(q), m); }); } same = s[0] == s[1]; }
        if (!same || ram[0] != ram[1]) { wrong++; std::printf("     seed %llu\n", (unsigned long long)(seed + uint64_t(round))); }
    }
    check(!wrong, std::to_string(rounds) + " programs of random instructions, " + std::to_string(wrong) + " differ");
}

// A guest that carries out a list of 64 bytes each: what | how often << 32, address, value, a7, a6, a0, a1, a2; a fault goes on with the next. What: 0 off, 1-4 store
// 1, 2, 4, 8 bytes, 5 loads, 6 call of the firmware, 7 page table, 8 go to the address with the value as sstatus, 9 atomic, 10 add the value to the half-word at the address, then a0 into a7.
static const uint32_t kGuest[] = {
#include "machine/hostile.inc"
};
constexpr uint64_t kField = 0x80300000, kSize = 32 << 20, kVirtio = 0x10001000;  // kField: where queues and buffers lie
struct Guest {
    std::string list, field = std::string(1 << 20, '\0'); std::mt19937_64 g;
    explicit Guest(uint64_t seed) : g(seed) {}
    void add(uint32_t what, uint64_t at = 0, uint64_t v = 0, uint32_t times = 1, uint64_t a7 = 0, uint64_t a6 = 0, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0) { const uint64_t r[8] = {what | uint64_t(times) << 32, at, v, a7, a6, a0, a1, a2}; list.append(reinterpret_cast<const char*>(r), 64); }
    void reg(int device, uint32_t r, uint64_t v) { add(3, kVirtio + device * 0x1000 + r, v); }
    template <class T> void put(uint64_t at, T v) { std::memcpy(&field[at - kField], &v, sizeof v); }
    void descriptor(uint64_t table, int i, uint64_t at, uint32_t n, uint16_t flags, uint16_t next) { put(table + 16 * i, at); put(table + 16 * i + 8, n); put(table + 16 * i + 12, flags); put(table + 16 * i + 14, next); }
    void wake(int d) { reg(d, 0x70, 0); reg(d, 0x70, 3); reg(d, 0x24, 1); reg(d, 0x20, 1); reg(d, 0x70, 15); }
    void queue(int d, int q, uint64_t size, uint64_t table, uint64_t offered, uint64_t used) { reg(d, 0x30, q); reg(d, 0x38, size); int r = 0x80; for (uint64_t a : {table, offered, used}) { reg(d, r, uint32_t(a)); reg(d, r + 4, a >> 32); r += 0x10; } reg(d, 0x44, 1); }
    uint64_t wild() {
        const uint64_t end = kRam + kSize;
        switch (g() % 12) { case 0: return 0; case 1: return ~0ull - g() % 4096; case 2: return end - g() % 64; case 3: return end + g() % 64; case 4: return kRam - 1 - g() % 64; case 5: return 0xffffffffull - g() % 16; case 6: return 1ull << (g() % 64);
            case 7: return kVirtio + g() % 0x8000; case 8: return 0x0c000000 + g() % 0x202000; case 9: return g(); case 10: return kRam + g() % kSize; default: return kField + g() % field.size(); }
    }
    uint64_t some() { return g() % 5 ? kField + g() % (field.size() - 8192) / 16 * 16 : wild(); }
    std::string image() { std::string s(0x110000, '\0'); std::memcpy(s.data(), kGuest, sizeof kGuest); add(0); if (list.size() > 0xf0000) list.resize(0xf0000); std::memcpy(&s[0x10000], list.data(), list.size()); return s.substr(0, 0x100000) + field; }
};
static std::string folder;
struct Result { double seconds, late; size_t said; bool off; };
// Runs it until it switches itself off, or `seconds` long; late: how long it took to stop.
static Result live(Guest& guest, double seconds, bool talk = false, uint32_t hot = 2) {
    const std::string kernel = folder + "/kernel"; write_all(kernel, guest.image()); Parts p; p.ram = kSize; p.kernel = kernel; p.disks = {folder + "/disk"}; p.out = folder + "/out"; p.ports = {"modelkaizo"}; p.hot = hot;
    Pc pc(p); size_t said = 0; unsigned sum = 0; pc.said = [&](int, const uint8_t* b, size_t n) { said += n; sum += b[0] + b[n - 1]; }; std::atomic<bool> over{false}; double asked = 0;
    std::thread t([&] { const double from = now_s(); for (int i = 0; !over && now_s() - from < seconds; i++) { if (talk && i % 8 == 0) pc.type(i % 3 == 2 ? kSerial : i % 3, std::string(size_t(i % 300), 'x')); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } asked = now_s(); pc.stop(); });
    const double from = now_s(); const bool off = pc.run(); const double end = now_s(); over = true; t.join(); return {end - from, off ? 0 : std::max(0.0, end - asked), said, off};
}

static void known_attacks() {
    const uint64_t table = kField, offered = kField + 0x2000, used = kField + 0x3000, buffer = kField + 0x4000;
    { Guest g(1); g.wake(3); g.queue(3, 0, 8, table, offered, used); g.reg(3, 0x38, 0); g.put<uint16_t>(offered + 2, 1); g.reg(3, 0x50, 0); const Result r = live(g, 5); check(r.off, "a queue whose size becomes 0 while it is in use"); }
    for (int d : {0, 1, 2, 3}) {
        Guest g(2); g.wake(d); g.queue(d, 0, 256, table, offered, used); if (!d) g.queue(0, 1, 256, table, offered, used), g.queue(0, 3, 256, table, offered, used);
        for (int i = 0; i < 256; i++) g.descriptor(table, i, kRam, uint32_t(kSize), uint16_t((d == 0 || i == 0) && d != 1 ? 1 : 3), uint16_t((i + 1) % 256));  // in a circle, each the whole memory
        g.put<uint16_t>(offered + 2, 256); g.reg(d, 0x50, 0); if (!d) g.reg(0, 0x50, 1), g.reg(0, 0x50, 3);
        const Result r = live(g, 0.2); check(r.late < 2, "device " + std::to_string(d) + ": 256 requests, each a circle of the whole memory: it stops after " + std::to_string(r.late) + " s");
    }
    { // a million times "the device is ready", and nobody takes the answers; then as many calls and characters
        Guest g(3); g.wake(0); g.queue(0, 3, 256, table, offered, used); g.put<uint16_t>(buffer + 4, 0); g.put<uint16_t>(buffer + 6, 1); g.descriptor(table, 0, buffer, 8, 0, 0); g.add(10, offered + 2, 256, 8000, kVirtio + 0x50, 0, 3);
        g.add(3, 0x10000000, 'x', 100000); g.add(6, 0, 0, 100000, 0x4442434e, 2, 'x'); const uint64_t before = peak_rss_bytes(); const Result r = live(g, 60); const double grown = double(peak_rss_bytes() - before) / 1e6;
        check(r.off && r.said == 200000 && grown < 50, "four million messages that nobody takes: " + std::to_string(int(grown)) + " MB more"); }
    { Guest g(4); g.add(7, 0, 8ull << 60 | (kRam >> 12) | 0xfffffull << 24); g.add(4, 0x1000, 1); const Result r = live(g, 0.1); check(!r.off && r.late < 2, "a page table that lies nowhere: every fault faults again, and it still stops"); }
    { Guest g(6); for (int round = 0; round < 3; round++) for (uint64_t at = 0; at < 16; at++) for (uint32_t what : {4, 3, 2, 1, 5}) g.add(what, at + (round == 1 ? 4096 * 512 : 0), 1, 20); const Result r = live(g, 5); check(r.off, "crooked addresses at the start of the address space"); }
    { Guest g(5); g.add(6, 0, 0, 1, 0x4442434e, 0, kSize, kRam); const Result r = live(g, 5); check(r.off && r.said <= kSize, "the whole memory as one message"); }
}

static void random_attacks(int rounds, uint64_t seed) {
    double worst = 0; int off = 0; const std::string disk = read_all(folder + "/disk"); const uint64_t before = rss_bytes(); uint64_t middle = 0;
    for (int i = 0; i < rounds; i++) {
        Guest g(seed + uint64_t(i)); auto& r = g.g; const bool code = i % 4 == 3;
        for (size_t k = 0; k + 8 <= g.field.size(); k += 8) if (r() % 3 == 0) g.put(kField + k, code ? r() : g.wild());  // everywhere something that may be taken for an address, a table, an instruction
        const auto devices = [&] {
            const int d = int(r() % 5), n = d ? 1 : 1 + int(r() % 6); g.wake(d);
            for (int k = 0; k < n; k++) {
                const int q = d ? 0 : int(r() % 6), size = 1 << (r() % 9); const uint64_t table = g.some(), offered = g.some(), used = g.some(); g.queue(d, q, r() % 12 ? size : r(), table, offered, used);
                const auto inside = [&](uint64_t a) { return a >= kField && a <= kField + g.field.size() - 8192; };
                if (inside(table)) for (int m = 0; m < size; m++) g.descriptor(table, m, g.some(), uint32_t(r() % 3 ? r() % 5000 : g.wild()), uint16_t(r() % 4 ? r() % 4 : r()), uint16_t(r() % size));
                if (inside(table) && d >= 2) { const uint64_t h = g.some(); if (inside(h)) { g.put<uint32_t>(h, uint32_t(r() % 10)); g.put<uint64_t>(h + 8, r() % 2 ? r() % 200 : g.wild() >> (r() % 10)); g.descriptor(table, 0, h, 16, 1, uint16_t(r() % size)); } }
                if (inside(offered)) { g.put<uint16_t>(offered + 2, uint16_t(r() % 4 ? r() % size + 1 : r())); for (int m = 0; m < size; m++) g.put<uint16_t>(offered + 4 + 2 * m, uint16_t(r() % 8 ? r() % size : r())); }
                if (!d && inside(table)) { const uint64_t h = g.some(); if (inside(h)) { g.put<uint32_t>(h, uint32_t(r() % 4 ? r() % 3 : r())); g.put<uint16_t>(h + 4, uint16_t(r() % 8)); g.put<uint16_t>(h + 6, uint16_t(r() % 3)); g.descriptor(table, 0, h, 8, 0, 0); } }
                g.reg(d, 0x50, r() % 8 ? uint64_t(q) : r());
            }
        };
        if (!code) for (int k = 0; k < 40; k++) switch (r() % 8) {
            case 0: case 1: case 2: devices(); break;
            case 3: for (int m = 0; m < 20; m++) g.add(uint32_t(1 + r() % 5), kVirtio + r() % 0x8000 / (r() % 4 ? 4 : 1) * (r() % 4 ? 4 : 1) % 0x8000, g.wild()); break;
            case 4: for (int m = 0; m < 20; m++) g.add(uint32_t(1 + r() % 5), 0x0c000000 + (r() % 2 ? r() % 0x2100 : 0x200000 + r() % 0x1100), g.wild()); break;
            case 5: { static const uint64_t e[8] = {0x10, 0x54494d45, 0x735049, 0x52464e43, 0x48534d, 0x4442434e, 0x4442434e, 1}; for (int m = 0; m < 10; m++) g.add(6, 0, 0, 1, r() % 10 ? e[r() % 8] : g.wild(), r() % 4, g.wild(), g.wild(), r() % 2 ? 0 : g.wild()); break; }
            case 6: for (int m = 0; m < 20; m++) g.add(uint32_t(r() % 5 ? 1 + r() % 5 : 9), g.wild(), g.wild()); break;
            default: for (int m = 0; m < 10; m++) g.add(uint32_t(1 + r() % 5), 0x10000000 + r() % 10, r()); break;
        }
        else for (int k = 0; k < 200; k++) { if (r() % 6 == 0) g.add(7, 0, (r() % 4 ? 8ull : r() % 16) << 60 | (r() % 2 ? g.some() : g.wild()) >> 12); g.add(8, g.some() + r() % 4096 / 2 * 2, (r() % 2) << 8 | 0x6020 | (r() % 4) << 18); }
        const Result l = live(g, code ? 0.1 : 0.4, i % 2, i % 3 ? 1 : 0); worst = std::max(worst, l.late); off += l.off; if (i == rounds / 2) middle = rss_bytes();
    }
    check(worst < 2, std::to_string(rounds) + " random attacks, " + std::to_string(off) + " came to their end, the others stopped within " + std::to_string(worst) + " s");
    check(read_all(folder + "/disk") == disk, "the disk that is only to be read is as it was"); check(File{}.is_open() == false && std::filesystem::file_size(fs_path(folder + "/out")) == 65536, "the other did not grow");
    const double grown = (double(rss_bytes()) - double(std::max(before, middle))) / 1e6; check(grown < 64, "memory in the second half: " + std::to_string(int(grown)) + " MB more");
}

int main(int argc, char** argv) {
    const auto dir = std::filesystem::temp_directory_path() / ("mk_machine_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())); std::filesystem::create_directories(dir); folder = utf8(dir);
    std::string disk(65536, '\0'); for (size_t i = 0; i < disk.size(); i++) disk[i] = char(i * 7 + i / 512); write_all(folder + "/disk", disk); write_all(folder + "/out", disk);
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 60; const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    try { processor("riscv-tests.bin", 134); processor("across.bin", 1); random_programs(rounds * 10, seed); known_attacks(); random_attacks(rounds, seed); } catch (const std::exception& e) { check(false, e.what()); }
    std::filesystem::remove_all(dir); std::printf(bad ? "%d FAILED\n" : "all right\n", bad); return bad ? 1 : 0;
}

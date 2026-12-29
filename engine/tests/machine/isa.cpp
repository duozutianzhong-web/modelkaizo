// The processor of the virtual PC against github.com/riscv-software-src/riscv-tests: builds none of them, runs the ELF files given until they write `tohost`.
//   g++ -std=c++20 -O3 -ffp-contract=off -Iengine/src engine/tests/machine/isa.cpp engine/src/machine/cpu.cpp -o isa && ./isa riscv-tests/isa/rv64*-[pv]-*
// rv64mi-p-pmpaddr fails on purpose: there is no protection of physical memory, the firmware is the host.
#include "machine/cpu.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <elf.h>
using namespace mk::vm;
struct None : Bus { bool load(uint64_t, int, uint64_t&) override { return false; } bool store(uint64_t, int, uint64_t) override { return false; } };
int main(int c, char** v) {
    int bad = 0; const uint64_t size = 64 << 20; uint8_t* ram = (uint8_t*)std::calloc(size, 1); const auto t0 = std::chrono::steady_clock::now(); uint64_t all = 0;
    for (int i = 1; i < c; i++) {
        std::ifstream f(v[i], std::ios::binary); std::vector<char> d((std::istreambuf_iterator<char>(f)), {}); auto* e = (Elf64_Ehdr*)d.data(); std::memset(ram, 0, size); uint64_t to = 0;
        for (int k = 0; k < e->e_phnum; k++) { auto* p = (Elf64_Phdr*)(d.data() + e->e_phoff) + k; if (p->p_type == PT_LOAD && p->p_paddr >= kRam && p->p_filesz) std::memcpy(ram + p->p_paddr - kRam, d.data() + p->p_offset, p->p_filesz); }
        auto* sh = (Elf64_Shdr*)(d.data() + e->e_shoff); for (int k = 0; k < e->e_shnum; k++) if (sh[k].sh_type == SHT_SYMTAB) for (uint64_t q = 0; q < sh[k].sh_size / sizeof(Elf64_Sym); q++) { auto* y = (Elf64_Sym*)(d.data() + sh[k].sh_offset) + q; if (!std::strcmp(d.data() + sh[sh[k].sh_link].sh_offset + y->st_name, "tohost")) to = y->st_value; }
        None bus; Cpu cpu(ram, size, bus); if (const char* h = std::getenv("HOT")) cpu.hot = uint32_t(std::atoi(h)); cpu.pc = e->e_entry; uint64_t r = 0, t = 0; cpu.clock = [&] { return t; };
        for (int k = 0; k < 400000 && !r; k++) { cpu.run(5000); t += 100; std::memcpy(&r, ram + to - kRam, 8); if (r && !(r & 1)) { r = 0; } }
        all += cpu.retired; if (r != 1) { bad++; std::printf("%s: %s %llu pc %llx\n", std::strrchr(v[i], '/') + 1, r ? "test" : "no end", (unsigned long long)(r >> 1), (unsigned long long)cpu.pc); }
    }
    std::printf("%d of %d right, %.0f million instructions in %.2f s\n", c - 1 - bad, c - 1, all / 1e6, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); return bad;
}

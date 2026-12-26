#include <stdint.h>
uint8_t cov_map[1 << 16]; uint32_t cov_prev;
void __sanitizer_cov_trace_pc(void) { uintptr_t p = (uintptr_t)__builtin_return_address(0); uint32_t h = (uint32_t)((p >> 1) * 2654435761u) >> 16; uint32_t i = (h ^ cov_prev) & 0xffff; if (cov_map[i] != 255) cov_map[i]++; cov_prev = h >> 1; }

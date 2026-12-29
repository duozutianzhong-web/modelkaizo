# Built like across.S. S reads through a large page of its own in the lower half; then the page leads elsewhere, and only another address of it is flushed.
.option norvc
_start: la t1, root; li t0, 0x200000cf; sd t0, 16(t1); la t2, mid; srli t0, t2, 2; ori t0, t0, 1; sd t0, 0(t1); li t0, 0x200000cf; sd t0, 0(t2)
  srli t1, t1, 12; li t0, 8 << 60; or t0, t0, t1; csrw satp, t0; sfence.vma
  li t0, 0x1800; csrc mstatus, t0; li t0, 0x800; csrs mstatus, t0; la t0, go; csrw mepc, t0; mret
go: la s0, word; li s1, 0x80000000; sub s1, s0, s1; ld a0, 0(s1)
  la t2, mid; sd zero, 0(t2); la t0, small; srli t0, t0, 2; ori t0, t0, 1; sd t0, 0(t2)
  la t1, small; srli t3, s1, 12; slli t3, t3, 3; add t1, t1, t3; la t0, other; srli t0, t0, 2; ori t0, t0, 0xcf; sd t0, 0(t1)
  li t0, 0x5000; sfence.vma t0; ld a1, 0(s1); li t0, 1; li t1, 5; li t2, 6; bne a0, t1, 1f; beq a1, t2, 2f
1: li t0, 3
2: la t1, tohost; sd t0, 0(t1); j 2b
.balign 4096, 0
word: .dword 5
.balign 4096, 0
other: .dword 6
.balign 4096, 0
root: .skip 4096
mid: .skip 4096
small: .skip 4096
.globl tohost
tohost: .dword 0

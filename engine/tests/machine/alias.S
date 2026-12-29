# Built like across.S. M mode maps the memory for S at the upper half and for U at the lower one. S runs a piece of the upper half; then U jumps to an address
# that differs from it in bits 60 and 61 only, which none may have: a fault of the fetch, cause 12, has to come.
.option norvc
_start: la t0, handler; csrw mtvec, t0; li t0, 0x200000cf; la t1, root; li t2, 258 * 8; add t2, t2, t1; sd t0, 0(t2); li t0, 0x200000df; sd t0, 16(t1)
  srli t1, t1, 12; li t0, 8 << 60; or t0, t0, t1; csrw satp, t0; sfence.vma
  la s0, piece; li s1, 0xffffffc000000000; add s0, s0, s1; li a0, 40; li s2, 0
  li t0, 0x1800; csrc mstatus, t0; li t0, 0x800; csrs mstatus, t0; csrw mepc, s0; mret
piece: addi a0, a0, -1; bnez a0, 1f; ecall
1: jr s0
low: li a0, 40; li s2, 1; li t0, 3 << 60; xor t0, t0, s0; jr t0
handler: csrr t0, mcause; bnez s2, judge
  li t1, 0x1800; csrc mstatus, t1; la t0, low; csrw mepc, t0; mret
judge: csrr t1, mcause; li t2, 12; bne t1, t2, 1f; csrr t1, mtval; li t2, 3 << 60; xor t2, t2, s0; li t0, 1; beq t1, t2, 2f
1: li t0, 3
2: la t1, tohost; sd t0, 0(t1); j 2b
.balign 4096, 0
root: .skip 4096
.globl tohost
tohost: .dword 0

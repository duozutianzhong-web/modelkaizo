# riscv64-linux-gnu-gcc -nostdlib -march=rv64gc -mabi=lp64d -Wl,-Ttext=0x80000000,--build-id=none,--no-relax -N -static -fno-pic; ours.bin has it, with the others here, in the form of riscv-tests.txt.
# M mode sets up pages and goes to S. There a jump leads to an instruction that lies across two pages, the second of which is away in all rounds but the last two;
# the handler in M puts it there. a0 counts what the instruction did, a1 the faults.
.option norvc
_start: la sp, table; li t0, 0x80000000 >> 12 << 10 | 0xcf; la t1, big; sd t0, 16(t1)
  la t1, root; la t0, mid; srli t0, t0, 2; ori t0, t0, 1; sd t0, 16(t1)
  la t1, mid; la t0, low; srli t0, t0, 2; ori t0, t0, 1; sd t0, 0(t1)
  la t1, low; li t2, 0x80000000 >> 2 | 0xcf; li t3, 512
1: sd t2, 0(t1); addi t1, t1, 8; addi t2, t2, 1024; addi t3, t3, -1; bnez t3, 1b
  la t0, handler; csrw mtvec, t0; la t0, root; srli t0, t0, 12; li t1, 8 << 60; or t0, t0, t1; csrw satp, t0; sfence.vma
  li a0, 0; li a1, 0; li s0, 8; la s1, low; la s2, second; srli s3, s2, 12; andi s3, s3, 511; slli s3, s3, 3; add s1, s1, s3; ld s4, 0(s1)
  li t0, 0x1800; csrc mstatus, t0; li t0, 0x800; csrs mstatus, t0; la t0, round; csrw mepc, t0; mret
handler: csrr t5, mcause; li t6, 9; beq t5, t6, called; addi a1, a1, 1; sd s4, 0(s1); sfence.vma s2; mret
called: csrr t5, mepc; addi t5, t5, 4; csrw mepc, t5; li t6, 3; bltu s0, t6, 1f; sd zero, 0(s1); sfence.vma s2
1: mret
.balign 4096, 0
.skip 3072
round: ecall
  addi t4, t4, 1
  j across
.skip 4096 - 3072 - 12 - 2
.option rvc
across: .word 0x00150513            # addi a0, a0, 1
.option norvc
second = . - 2
  addi s0, s0, -1
  beqz s0, end
  la t0, round; jr t0
end: li t0, 8; li t1, 1; beq a0, t0, 1f; li t1, 3
1: la t0, tohost; sd t1, 0(t0); j 1b
.balign 4096, 0
root: .skip 4096
mid: .skip 4096
low: .skip 4096
table: big: .skip 64
.globl tohost
tohost: .dword 0

// hostile.inc: riscv64-unknown-elf-gcc -march=rv64g_zicsr_zifencei -mabi=lp64d -nostdlib -nostartfiles -Ttext=0x80200000 -Wl,-N, its .text as words
 .option norvc
_start: j start
 .word 0
 .dword 0x200000
 .dword 0x200000
 .dword 0, 0, 0, 0
 .ascii "RSC\x05"
 .word 0
start: la t0, trap
 csrw stvec, t0
 li s0, 0x80210000
 li t0, 0x6000
 csrs sstatus, t0
loop: csrw sscratch, s0
 lwu t1, 0(s0)
 lwu s1, 4(s0)
 ld t2, 8(s0)
 ld t3, 16(s0)
 ld a7, 24(s0)
 ld a6, 32(s0)
 ld a0, 40(s0)
 ld a1, 48(s0)
 ld a2, 56(s0)
again: beqz t1, end
 li t0, 1
 beq t1, t0, 1f
 li t0, 2
 beq t1, t0, 2f
 li t0, 3
 beq t1, t0, 3f
 li t0, 4
 beq t1, t0, 4f
 li t0, 5
 beq t1, t0, 5f
 li t0, 6
 beq t1, t0, 6f
 li t0, 7
 beq t1, t0, 7f
 li t0, 8
 beq t1, t0, 8f
 li t0, 9
 beq t1, t0, 9f
 lhu t4, 0(t2)
 add t4, t4, t3
 sh t4, 0(t2)
 sw a0, 0(a7)
 j next
1: sb t3, 0(t2)
 j next
2: sh t3, 0(t2)
 j next
3: sw t3, 0(t2)
 j next
4: sd t3, 0(t2)
 j next
5: lw t4, 0(t2)
 lb t4, 0(t2)
 ld t4, 0(t2)
 j next
6: mv s2, a0
 mv s3, a1
 ecall
 mv a0, s2
 mv a1, s3
 j next
7: csrw satp, t3
 sfence.vma
 j next
8: csrw sepc, t2
 csrw sstatus, t3
 sret
9: amoadd.d t4, t3, (t2)
 sfence.vma t2, x0
 fence.i
next: addi s1, s1, -1
 bgtz s1, again
 addi s0, s0, 64
 j loop
end: li a7, 0x53525354
 li a6, 0
 li a0, 0
 li a1, 0
 ecall
 .balign 4
trap: csrr s0, sscratch
 addi s0, s0, 64
 j loop

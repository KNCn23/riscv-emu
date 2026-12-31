# Entry point: hart 0 gets a stack, clears .bss and calls kmain.
.section .text.boot
.global _start
_start:
    csrr    t0, mhartid
    bnez    t0, park
    la      sp, _stack_top
    la      t0, trap_entry
    csrw    mtvec, t0

    la      t0, _bss_start
    la      t1, _bss_end
1:  bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b

2:  call    kmain
park:
    wfi
    j       park

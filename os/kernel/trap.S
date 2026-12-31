# Trap entry and exit. This is also the context switch: every register of the
# interrupted task goes into its Frame, and trap_handler returns the Frame to
# continue with, which may belong to another task.
#
# mscratch always holds the Frame of the running task. Registers are saved
# there and not on the task's stack, so a task with a broken stack pointer can
# still be stopped cleanly.

.text
.balign 4
.global trap_entry
trap_entry:
    csrrw   t6, mscratch, t6        # t6 = frame, mscratch = the task's t6
    .irp    n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    sw      x\n, 4*\n(t6)
    .endr
    csrr    t0, mscratch
    sw      t0, 4*31(t6)
    csrr    t0, mepc
    sw      t0, 0(t6)               # slot 0 holds the pc
    csrr    t0, mstatus
    sw      t0, 4*32(t6)

    la      sp, _stack_top
    call    trap_handler

.global trap_return                 # void trap_return(Frame *next)
trap_return:
    csrw    mscratch, a0
    lw      t0, 0(a0)
    csrw    mepc, t0
    lw      t0, 4*32(a0)
    csrw    mstatus, t0
    mv      t6, a0
    .irp    n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    lw      x\n, 4*\n(t6)
    .endr
    lw      t6, 4*31(t6)
    mret

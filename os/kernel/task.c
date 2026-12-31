/* Tasks, the round-robin scheduler, semaphores and the trap handler. */
#include "task.h"
#include "riscv.h"
#include "timer.h"
#include "mem.h"
#include "uart.h"

#define STACK_MAGIC 0x5afe57acu

Task  tasks[MAX_TASKS]; /* task 0 is the idle task */
Task *current;
static u32 tick_count;

void trap_return(Frame *next) __attribute__((noreturn));

/* ---- creating and ending tasks ------------------------------------------ */

static void end_task(Task *t) {
    t->state = TASK_FREE;
    if (t->on_exit) sem_post(t->on_exit);
}

static void task_exit(void) { /* where a task's entry function returns to */
    irq_save();
    end_task(current);
    task_yield(); /* never comes back */
}

int task_create(const char *name, void (*entry)(void), Semaphore *on_exit) {
    u32 irq = irq_save();
    int id = 0;
    while (id < MAX_TASKS && tasks[id].state != TASK_FREE) id++;
    if (id < MAX_TASKS) {
        Task *t = &tasks[id];
        if (!t->stack) t->stack = kmalloc(STACK_BYTES); /* kept for reuse */
        if (!t->stack) id = MAX_TASKS;
        else {
            t->stack[0] = STACK_MAGIC;
            t->frame.regs[0] = (u32)entry;
            t->frame.regs[1] = (u32)task_exit; /* ra */
            t->frame.regs[2] = (u32)t->stack + STACK_BYTES; /* sp */
            t->frame.mstatus = MSTATUS_MPP | MSTATUS_MPIE; /* interrupts on */
            t->name = name;
            t->ticks = 0;
            t->on_exit = on_exit;
            t->state = TASK_READY;
        }
    }
    irq_restore(irq);
    return id < MAX_TASKS ? id : -1;
}

int task_kill(int id) {
    u32 irq = irq_save();
    int ok = id > 0 && id < MAX_TASKS && tasks[id].state != TASK_FREE &&
             &tasks[id] != current;
    if (ok) end_task(&tasks[id]);
    irq_restore(irq);
    return ok;
}

/* ---- scheduling --------------------------------------------------------- */

static void pick_next(void) {
    int me = (int)(current - tasks);
    for (int step = 1; step <= MAX_TASKS; step++) {
        int id = (me + step) % MAX_TASKS;
        if (id != 0 && tasks[id].state == TASK_READY) {
            current = &tasks[id];
            return;
        }
    }
    current = &tasks[0]; /* nothing to do: idle */
}

static void on_tick(void) {
    tick_count++;
    current->ticks++;
    for (int i = 1; i < MAX_TASKS; i++)
        if (tasks[i].state == TASK_SLEEPING &&
            (s32)(tick_count - tasks[i].wake_at) >= 0)
            tasks[i].state = TASK_READY;
}

void task_yield(void) { asm volatile("ecall" ::: "memory"); }

void task_sleep_ms(u32 ms) {
    u32 irq = irq_save();
    current->wake_at = tick_count + 1 + ms * TICKS_PER_S / 1000;
    current->state = TASK_SLEEPING;
    task_yield();
    irq_restore(irq);
}

void sched_start(void) {
    current = &tasks[0];
    trap_return(&current->frame);
}

/* ---- semaphores --------------------------------------------------------- */

void sem_wait(Semaphore *s) {
    u32 irq = irq_save();
    while (s->count == 0) {
        current->waits_for = s;
        current->state = TASK_WAITING;
        task_yield();
    }
    s->count--;
    irq_restore(irq);
}

void sem_post(Semaphore *s) {
    u32 irq = irq_save();
    s->count++;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_WAITING && tasks[i].waits_for == s) {
            tasks[i].state = TASK_READY;
            break;
        }
    }
    irq_restore(irq);
}

/* ---- traps -------------------------------------------------------------- */

static const char *cause_name(u32 cause) {
    switch (cause) {
    case 0: return "misaligned jump";
    case 1: return "instruction access fault";
    case 2: return "illegal instruction";
    case 3: return "breakpoint";
    case 4: return "misaligned load";
    case 5: return "load access fault";
    case 6: return "misaligned store";
    case 7: return "store access fault";
    }
    return "unexpected trap";
}

static void fault(const char *what, u32 cause, u32 mtval) {
    uart_puts("\n[trap] task ");
    uart_print_dec((u32)(current - tasks));
    uart_puts(" (");
    uart_puts(current->name);
    uart_puts("): ");
    uart_puts(what);
    uart_puts("\n       mcause=");
    uart_print_dec(cause);
    uart_puts(" mepc=");
    uart_print_hex(current->frame.regs[0]);
    uart_puts(" mtval=");
    uart_print_hex(mtval);
    uart_putc('\n');
    if (current == &tasks[0]) {
        uart_puts("[trap] the idle task cannot be killed, halting\n");
        *(volatile u32 *)0x00100000 = 1u << 16 | 0x3333;
    }
    uart_puts("[trap] task killed\n");
    end_task(current);
}

/* Called by trap.S with interrupts off. */
Frame *trap_handler(void) {
    u32 cause = csr_read(mcause), mtval = csr_read(mtval);

    if (cause == (0x80000000u | 7)) { /* timer */
        timer_rearm();
        on_tick();
    } else if (cause == 11) {         /* ecall: task_yield */
        current->frame.regs[0] += 4;
    } else {
        fault(cause_name(cause), cause, mtval);
    }
    if (current->state != TASK_FREE && current->stack[0] != STACK_MAGIC)
        fault("stack overflow", cause, mtval);

    pick_next();
    return &current->frame;
}

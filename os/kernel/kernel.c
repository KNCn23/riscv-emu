#include "riscv.h"
#include "uart.h"
#include "timer.h"
#include "mem.h"
#include "task.h"
#include "shell.h"

static void idle(void) {
    for (;;) asm volatile("wfi");
}

void kmain(void) {
    uart_init();
    timer_init();

    uart_puts("[boot] UART ready\n[boot] timer tick = ");
    uart_print_dec(1000 / TICKS_PER_S);
    uart_puts(" ms\n[boot] heap = ");
    uart_print_dec(kheap_total());
    uart_puts(" bytes\n");

    task_create("idle", idle, NULL); /* first, so that it is task 0 */
    task_create("shell", shell_run, NULL);
    uart_puts("[boot] starting scheduler\n");
    sched_start();
}

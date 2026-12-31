/* Line editor and commands. Runs as an ordinary task. */
#include "shell.h"
#include "uart.h"
#include "timer.h"
#include "mem.h"
#include "task.h"

#define LINE_MAX 128

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static char read_key(void) {
    int c;
    while ((c = uart_getc()) < 0) task_sleep_ms(0); /* until the next tick */
    return (char)c;
}

static void read_line(char *buf) {
    int n = 0;
    for (;;) {
        char c = read_key();
        if (c == '\r' || c == '\n') {
            buf[n] = 0;
            uart_putc('\n');
            return;
        }
        if ((c == 0x7f || c == 0x08) && n > 0) {
            n--;
            uart_puts("\b \b");
        } else if (c >= 32 && c < 127 && n < LINE_MAX - 1) {
            buf[n++] = c;
            uart_putc(c);
        }
    }
}

/* ---- commands ----------------------------------------------------------- */

static void cmd_banner(const char *arg) {
    (void)arg;
    uart_puts("\n"
              "  mini-riscv-os\n"
              "  RV32IMA bare-metal kernel, preemptive tasks\n\n");
}

static void cmd_echo(const char *arg) { uart_puts(arg); uart_putc('\n'); }

static void cmd_clear(const char *arg) { (void)arg; uart_puts("\x1b[2J\x1b[H"); }

static void cmd_uptime(const char *arg) {
    (void)arg;
    uart_puts("Uptime: ");
    uart_print_dec(timer_ms());
    uart_puts(" ms\n");
}

static void cmd_mem(const char *arg) {
    (void)arg;
    uart_puts("Kernel: ");
    uart_print_dec(kimage_size());
    uart_puts(" bytes\nHeap:   ");
    uart_print_dec(kheap_used());
    uart_puts(" / ");
    uart_print_dec(kheap_total());
    uart_puts(" bytes used\n");
}

static void cmd_ps(const char *arg) {
    static const char *const states[] = {"", "READY", "SLEEPING", "WAITING"};
    (void)arg;
    uart_puts("ID  NAME      STATE     TICKS\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        Task *t = &tasks[i];
        if (t->state == TASK_FREE) continue;
        uart_print_dec_padded((u32)i, 4);
        uart_puts_padded(t->name, 10);
        uart_puts_padded(t == current ? "RUNNING" : states[t->state], 10);
        uart_print_dec(t->ticks);
        uart_putc('\n');
    }
}

static void spin(void) { /* never yields: only the timer can take the CPU away */
    for (;;) asm volatile("");
}

static void cmd_spin(const char *arg) {
    (void)arg;
    int id = task_create("spin", spin, NULL);
    if (id < 0) { uart_puts("No free task slot.\n"); return; }
    uart_puts("Task ");
    uart_print_dec((u32)id);
    uart_puts(" is spinning. Watch it with 'ps', stop it with 'kill ");
    uart_print_dec((u32)id);
    uart_puts("'.\n");
}

static void cmd_kill(const char *arg) {
    if (arg[0] < '0' || arg[0] > '9' || arg[1]) uart_puts("usage: kill ID\n");
    else if (task_kill(arg[0] - '0'))           uart_puts("Killed.\n");
    else uart_puts("No such task, or it cannot be killed.\n");
}

static void crash_illegal(void) { asm volatile(".word 0"); }
static void crash_load(void)    { (void)*(volatile u32 *)0; }
static void crash_store(void)   { *(volatile u32 *)0 = 1; }
static void crash_jump(void)    { asm volatile("jr zero"); }
static void crash_stack(void) {
    asm volatile("li sp, 0\n 1: addi sp, sp, -16\n sw ra, 0(sp)\n j 1b");
}

static void cmd_crash(const char *arg) {
    static const struct { const char *name; void (*run)(void); } kinds[] = {
        {"illegal", crash_illegal}, {"load", crash_load}, {"store", crash_store},
        {"jump", crash_jump},       {"stack", crash_stack},
    };
    if (!*arg) arg = "illegal";
    for (u32 i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if (!streq(arg, kinds[i].name)) continue;
        Semaphore done = {0};
        if (task_create("crash", kinds[i].run, &done) < 0) {
            uart_puts("No free task slot.\n");
            return;
        }
        sem_wait(&done);
        uart_puts("The shell is still here.\n");
        return;
    }
    uart_puts("usage: crash [illegal|load|store|jump|stack]\n");
}

static void test_device(u32 v) {
    *(volatile u32 *)0x00100000 = v;
    for (;;) {}
}
static void cmd_reboot(const char *arg)   { (void)arg; test_device(0x7777); }
static void cmd_poweroff(const char *arg) {
    (void)arg;
    uart_puts("Bye.\n");
    test_device(0x5555);
}

static void cmd_help(const char *arg);

static const struct {
    const char *name, *help;
    void (*run)(const char *arg);
} commands[] = {
    {"help",     "Show this message",                         cmd_help},
    {"ps",       "List tasks and the timer ticks they used",  cmd_ps},
    {"spin",     "Start a task that never gives up the CPU",  cmd_spin},
    {"kill",     "Stop a task: kill ID",                      cmd_kill},
    {"crash",    "Break something: crash [illegal|load|store|jump|stack]", cmd_crash},
    {"uptime",   "Show milliseconds since boot",              cmd_uptime},
    {"mem",      "Show kernel size and heap usage",           cmd_mem},
    {"echo",     "Print arguments",                           cmd_echo},
    {"clear",    "Clear the screen",                          cmd_clear},
    {"banner",   "Reprint the boot banner",                   cmd_banner},
    {"reboot",   "Reset the machine",                         cmd_reboot},
    {"poweroff", "Switch the machine off",                    cmd_poweroff},
};
#define N_COMMANDS (sizeof commands / sizeof commands[0])

static void cmd_help(const char *arg) {
    (void)arg;
    uart_puts("Available commands:\n");
    for (u32 i = 0; i < N_COMMANDS; i++) {
        uart_puts("  ");
        uart_puts_padded(commands[i].name, 10);
        uart_puts(commands[i].help);
        uart_putc('\n');
    }
}

static void dispatch(char *line) {
    while (*line == ' ') line++;
    if (!*line) return;
    char *arg = line;
    while (*arg && *arg != ' ') arg++;
    if (*arg) *arg++ = 0;
    while (*arg == ' ') arg++;

    for (u32 i = 0; i < N_COMMANDS; i++) {
        if (streq(line, commands[i].name)) {
            commands[i].run(arg);
            return;
        }
    }
    uart_puts("unknown command: ");
    uart_puts(line);
    uart_puts(" (try 'help')\n");
}

void shell_run(void) {
    static char line[LINE_MAX];
    cmd_banner("");
    uart_puts("Type 'help' to see commands.\n\n");
    for (;;) {
        uart_puts("mini> ");
        read_line(line);
        dispatch(line);
    }
}

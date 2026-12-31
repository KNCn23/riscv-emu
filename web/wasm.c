/* The browser host: the counterpart of src/main.c for the demo page.
 *
 * Time follows the instruction count: one instruction takes one tick of the
 * 10 MHz timer, so the machine runs at 10 million instructions per second and
 * a busy guest cannot freeze the page. Waiting in WFI skips ahead.
 *
 * Like a debugger, it finds the kernel's task table through the ELF symbols. */
#include "../src/rv.h"

#include <string.h>

enum { RAM_SIZE = 2 << 20, MAX_ELF = 256 << 10, MAX_OUT = 1 << 16, MAX_IN = 1 << 12 };
enum { LANES = 8, COLUMNS = 512, SLICE = 32 };
enum { COLUMN = RV_TIME_HZ / 100 }; /* one timer interrupt of the kernel */

/* struct Task in os/kernel/task.h */
enum { TASK_SIZE = 160, TASK_STATE = 132, TASK_NAME = 136, TASK_TICKS = 140 };

static rv_machine m;
static uint8_t ram[RAM_SIZE], elf[MAX_ELF], out[MAX_OUT], in[MAX_IN];
static uint32_t in_pos, in_len, out_len;
static uint32_t tasks_at, current_at;
static uint64_t now;

/* Who had the CPU: ticks per task in each column, and which tasks faulted. */
static uint32_t share[COLUMNS][LANES];
static uint32_t faults[COLUMNS];
static uint32_t in_kernel; /* ticks not yet given to a task */
static uint64_t column;
static uint32_t phase; /* columns end where the kernel's timer interrupts are */

static uint64_t column_end(void) { return (column + 1) * COLUMN + phase; }

static void on_tx(void *ctx, uint8_t byte) {
    (void)ctx;
    if (out_len < MAX_OUT) out[out_len++] = byte;
}

static uint32_t peek(uint32_t addr) {
    uint32_t v = 0;
    return rv_in_ram(&m, addr, 4) && rv_load(&m, addr, 4, &v) ? v : 0;
}

/* Index of the running task, LANES before the scheduler has started. */
static uint32_t running(void) {
    uint32_t p = peek(current_at);
    return p >= tasks_at && p < tasks_at + LANES * TASK_SIZE ? (p - tasks_at) / TASK_SIZE : LANES;
}

/* Time in the trap handler, where interrupts are off, counts for the task the
 * kernel continues with. */
static void pass_time(uint32_t ticks, uint32_t task) {
    in_kernel += ticks;
    if (task < LANES && m.mie_bit) {
        share[column % COLUMNS][task] += in_kernel;
        in_kernel = 0;
    }
    now += ticks;
    while (now >= column_end()) {
        column++;
        memset(share[column % COLUMNS], 0, sizeof share[0]);
        faults[column % COLUMNS] = 0;
    }
}

/* Run at most n instructions; false if the machine is waiting or stopped. */
static bool run(uint32_t n) {
    while (in_pos < in_len && rv_uart_rx(&m, in[in_pos])) in_pos++;
    if (in_pos == in_len) in_pos = in_len = 0;

    uint64_t steps = m.steps, traps = m.traps;
    uint32_t task = running();
    rv_set_time(&m, now);
    rv_status st = rv_run(&m, n);
    if (m.traps != traps && m.mcause < RV_EXC_ECALL_M && task < LANES)
        faults[column % COLUMNS] |= 1u << task;
    if (phase == 0 && m.mtimecmp >> 32 == 0) phase = (uint32_t)(m.mtimecmp % COLUMN);
    pass_time((uint32_t)(m.steps - steps), running());
    return st == RV_RUNNING;
}

/* Skip to the next timer interrupt, but not past end. */
static void sleep_until(uint64_t end) {
    uint64_t next = column_end();
    if (next > end) next = end;
    if (m.mtimecmp > now && m.mtimecmp < next) next = m.mtimecmp;
    pass_time((uint32_t)(next - now), running());
}

/* ---- calls from the page ------------------------------------------------ */

uint8_t *demo_elf(void) { return elf; }

/* NULL, or what is wrong with the file. */
const char *demo_boot(uint32_t len) {
    memset(ram, 0, sizeof ram);
    memset(share, 0, sizeof share);
    memset(faults, 0, sizeof faults);
    now = column = 0;
    phase = in_kernel = 0;
    in_pos = in_len = 0;
    rv_init(&m, ram, RAM_SIZE, on_tx, NULL);
    if (len > MAX_ELF) return "file too large";
    const char *err = rv_load_elf(&m, elf, len);
    if (err) return err;
    if (!rv_elf_symbol(elf, len, "tasks", &tasks_at) ||
        !rv_elf_symbol(elf, len, "current", &current_at))
        return "no task table";
    return NULL;
}

void demo_type(uint32_t byte) {
    if (in_len < MAX_IN) in[in_len++] = (uint8_t)byte;
}

rv_status demo_advance(uint32_t ticks) {
    uint64_t end = now + ticks;
    while (now < end && m.status <= RV_WAITING) {
        uint64_t left = end - now, in_column = column_end() - now;
        if (left > in_column) left = in_column;
        if (!run(left < SLICE ? (uint32_t)left : SLICE) && m.status == RV_WAITING)
            sleep_until(end);
    }
    return m.status;
}

/* One instruction, sleeping first if the machine is waiting. */
rv_status demo_step(void) {
    uint64_t before = m.steps;
    while (m.steps == before && m.status <= RV_WAITING) {
        run(1);
        if (m.steps == before) sleep_until(UINT64_MAX);
    }
    return m.status;
}

rv_status demo_next_trap(void) {
    uint64_t before = m.traps;
    for (int i = 0; i < 10 * COLUMN && m.traps == before && m.status <= RV_WAITING; i++)
        demo_step();
    return m.status;
}

/* Everything the page shows, as 32-bit words; app.js knows the order. */
const uint32_t *demo_info(void) {
    static uint32_t w[64 + 3 * LANES];
    uint32_t *p = w;
    for (int i = 0; i < 32; i++) *p++ = m.x[i];
    *p++ = m.pc;
    *p++ = 3u << 11 | (uint32_t)m.mpie_bit << 7 | (uint32_t)m.mie_bit << 3;
    *p++ = m.mepc;
    *p++ = m.mcause;
    *p++ = m.mtval;
    *p++ = m.status;
    *p++ = running();
    *p++ = (uint32_t)m.steps;
    *p++ = (uint32_t)(m.steps >> 32);
    *p++ = (uint32_t)m.traps;
    *p++ = (uint32_t)(now / (RV_TIME_HZ / 1000));
    *p++ = (uint32_t)column;
    *p++ = COLUMNS;
    *p++ = COLUMN;
    *p++ = (uint32_t)(uintptr_t)share;
    *p++ = (uint32_t)(uintptr_t)faults;
    *p++ = (uint32_t)(uintptr_t)ram;
    *p++ = (uint32_t)(uintptr_t)out;
    *p++ = out_len;
    for (uint32_t i = 0; i < LANES; i++) {
        uint32_t t = tasks_at + i * TASK_SIZE;
        *p++ = peek(t + TASK_STATE);
        *p++ = peek(t + TASK_NAME);
        *p++ = peek(t + TASK_TICKS);
    }
    return w;
}

void demo_output_taken(void) { out_len = 0; }

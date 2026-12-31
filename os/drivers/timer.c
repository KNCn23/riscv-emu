/* CLINT machine timer. */
#include "timer.h"
#include "riscv.h"

#define MTIMECMP ((volatile u32 *)0x02004000)
#define MTIME    ((volatile u32 *)0x0200bff8)
#define INTERVAL (TIMER_HZ / TICKS_PER_S)

static u64 boot_time, next;

static u64 read_mtime(void) {
    u32 hi, lo;
    do { hi = MTIME[1]; lo = MTIME[0]; } while (hi != MTIME[1]);
    return (u64)hi << 32 | lo;
}

static void set_mtimecmp(u64 t) {
    MTIMECMP[1] = 0xffffffff; /* no early interrupt between the two halves */
    MTIMECMP[0] = (u32)t;
    MTIMECMP[1] = (u32)(t >> 32);
}

void timer_init(void) {
    boot_time = read_mtime();
    next = boot_time + INTERVAL;
    set_mtimecmp(next);
    csr_set(mie, MIE_MTIE);
}

void timer_rearm(void) {
    u64 now = read_mtime();
    next += INTERVAL;
    if (next <= now) next = now + INTERVAL; /* fell behind: skip ticks */
    set_mtimecmp(next);
}

u32 timer_ms(void) {
    /* 64-bit division by hand; there is no libgcc here. */
    u64 rest = read_mtime() - boot_time;
    u32 q = 0;
    for (int bit = 31; bit >= 0; bit--) {
        u64 part = (u64)(TIMER_HZ / 1000) << bit;
        if (rest >= part) { rest -= part; q |= 1u << bit; }
    }
    return q;
}

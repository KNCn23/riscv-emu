/* Command-line host: loads an ELF file and connects the UART to the terminal. */
#ifndef _WIN32
#define _DEFAULT_SOURCE /* nanosleep */
#endif
#include "rv.h"
#include "term.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

enum { SLICE = 20000, ICOUNT_SLICE = 1000, ESCAPE = 1 /* Ctrl-A */ };

static const char usage[] =
    "usage: riscv-emu [options] kernel.elf\n"
    "  -m MIB         RAM size in MiB, 1 to 1024 (default 16)\n"
    "  --icount       run on a virtual clock (10 instructions per tick, idle time\n"
    "                 skipped) and read all input first: every run is identical\n"
    "  --max-steps N  stop after N instructions, with exit code 124\n"
    "  --stats        print instruction and trap counts at the end\n"
    "In a terminal, Ctrl-A x quits and Ctrl-A Ctrl-A sends Ctrl-A.\n";

static void uart_tx(void *ctx, uint8_t byte) {
    (void)ctx;
    putchar(byte);
}

static uint8_t *read_all(FILE *f, size_t *len) {
    size_t cap = 1 << 16, n = 0, got;
    uint8_t *buf = malloc(cap);
    while (buf && (got = fread(buf + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) {
            uint8_t *bigger = realloc(buf, cap *= 2);
            if (!bigger) free(buf);
            buf = bigger;
        }
    }
    *len = n;
    return buf;
}

static bool number(const char *s, uint64_t max, uint64_t *out) {
    char *end;
    if (*s < '0' || *s > '9') return false;
    *out = strtoull(s, &end, 10);
    return *end == 0 && *out <= max;
}

static int fail(const char *what, const char *why) {
    fprintf(stderr, "riscv-emu: %s: %s\n", what, why);
    return 2;
}

static void nap_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec t = {0, (long)ms * 1000000};
    nanosleep(&t, NULL);
#endif
}

/* ---- the two clocks ----------------------------------------------------- */

typedef struct {
    bool     eof, escaped, quit;
    int      held; /* a byte the UART had no room for, or -1 */
    uint64_t start_us;
} live_host;

static void feed(rv_machine *m, live_host *h, int wait_ms) {
    for (;;) {
        if (h->held >= 0) {
            if (!rv_uart_rx(m, (uint8_t)h->held)) return;
            h->held = -1;
        }
        if (h->eof) {
            if (wait_ms > 0) nap_ms((unsigned)wait_ms);
            return;
        }
        int c = term_read(wait_ms);
        wait_ms = 0;
        if (c == -2) h->eof = true;
        if (c < 0) return;
        if (term_is_tty()) {
            if (h->escaped) {
                h->escaped = false;
                if (c == 'x') { h->quit = true; return; }
                if (c != ESCAPE) continue;
            } else if (c == ESCAPE) {
                h->escaped = true;
                continue;
            }
        }
        h->held = c;
    }
}

static rv_status run_live(rv_machine *m, live_host *h, uint64_t max_steps) {
    rv_status st = RV_RUNNING;
    while (st <= RV_WAITING && !h->quit && m->steps < max_steps) {
        uint64_t left = max_steps - m->steps;
        /* us * 10 = ticks of the 10 MHz timer */
        rv_set_time(m, (term_now_us() - h->start_us) * (RV_TIME_HZ / 1000000));
        st = rv_run(m, left < SLICE ? left : SLICE);
        fflush(stdout);
        int wait = 0;
        if (st == RV_WAITING) {
            uint64_t ticks = m->mtimecmp > m->mtime ? m->mtimecmp - m->mtime : 0;
            uint64_t ms = ticks / (RV_TIME_HZ / 1000);
            wait = ms > 10 ? 10 : (int)ms;
        }
        feed(m, h, wait);
    }
    return st;
}

static rv_status run_icount(rv_machine *m, const uint8_t *in, size_t len,
                            size_t *pos, uint64_t *clock, uint64_t max_steps) {
    rv_status st = RV_RUNNING;
    while (st <= RV_WAITING && m->steps < max_steps) {
        uint64_t left = max_steps - m->steps, before = m->steps;
        while (*pos < len && rv_uart_rx(m, in[*pos])) ++*pos;
        rv_set_time(m, *clock);
        st = rv_run(m, left < ICOUNT_SLICE ? left : ICOUNT_SLICE);
        *clock += (m->steps - before + 9) / 10;
        if (st == RV_WAITING) {
            if (!(m->mie & RV_IRQ_TIMER) || m->mtimecmp == UINT64_MAX) break;
            if (m->mtimecmp > m->mtime) *clock += m->mtimecmp - m->mtime;
        }
    }
    return st;
}

/* ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    const char *path = NULL;
    uint64_t mib = 16, max_steps = UINT64_MAX;
    bool icount = false, stats = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (strcmp(a, "-m") == 0) {
            if (!number(v, 1024, &mib) || mib == 0) return fail("-m", "expected 1 to 1024");
            i++;
        } else if (strcmp(a, "--max-steps") == 0) {
            if (!number(v, UINT64_MAX, &max_steps)) return fail(a, "expected a number");
            i++;
        } else if (strcmp(a, "--icount") == 0) {
            icount = true;
        } else if (strcmp(a, "--stats") == 0) {
            stats = true;
        } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            fputs(usage, stdout);
            return 0;
        } else if (a[0] == '-' || path) {
            fputs(usage, stderr);
            return 2;
        } else {
            path = a;
        }
    }
    if (!path) {
        fputs(usage, stderr);
        return 2;
    }

    FILE *f = fopen(path, "rb");
    if (!f) return fail(path, "cannot open");
    size_t elf_len, in_len = 0, in_pos = 0;
    uint8_t *elf = read_all(f, &elf_len), *input = NULL;
    fclose(f);
    uint32_t ram_size = (uint32_t)mib << 20;
    uint8_t *ram = malloc(ram_size);
    if (!elf || !ram) return fail(path, "out of memory");

    if (icount && !(input = read_all(stdin, &in_len)))
        return fail("stdin", "out of memory");
    term_open();

    rv_machine m;
    live_host host = {.held = -1, .start_us = term_now_us()};
    uint64_t steps = 0, traps = 0, clock = 0;
    rv_status st;
    do {
        memset(ram, 0, ram_size);
        rv_init(&m, ram, ram_size, uart_tx, NULL);
        const char *err = rv_load_elf(&m, elf, elf_len);
        if (err) {
            free(ram);
            free(elf);
            free(input);
            return fail(path, err);
        }
        m.x[10] = 0; /* a0: hart id, a1: no device tree */
        st = icount ? run_icount(&m, input, in_len, &in_pos, &clock, max_steps - steps)
                    : run_live(&m, &host, max_steps - steps);
        steps += m.steps;
        traps += m.traps;
    } while (st == RV_RESET && steps < max_steps);
    fflush(stdout);

    if (stats) {
        double s = (double)(term_now_us() - host.start_us) / 1e6;
        fprintf(stderr, "\n%llu instructions, %llu traps, %.2f s\n",
                (unsigned long long)steps, (unsigned long long)traps, s);
    }
    free(ram);
    free(elf);
    free(input);

    if (st == RV_POWEROFF) return (int)(m.exit_code & 0xff);
    if (st == RV_LOCKUP) {
        fprintf(stderr, "riscv-emu: locked up: the trap handler at 0x%08x traps itself "
                "(mcause %u, mtval 0x%08x)\n", (unsigned)m.mepc, (unsigned)m.mcause,
                (unsigned)m.mtval);
        return 3;
    }
    if (host.quit) return 0;
    if (steps >= max_steps) {
        fputs("riscv-emu: instruction limit reached\n", stderr);
        return 124;
    }
    fputs("riscv-emu: the guest waits for an interrupt that cannot come\n", stderr);
    return 3;
}

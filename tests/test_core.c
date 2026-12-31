/* What riscv-tests leaves out: illegal encodings, accesses outside RAM,
 * devices, interrupts and damaged ELF files. */
#include "../src/rv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RAM_SIZE = 4096, HANDLER = 0x800 };

static uint8_t *ram; /* on the heap, so that sanitizers guard both ends */
static rv_machine m;
static int checks, failures;
static char tx[16];
static unsigned tx_len;

#define CHECK(cond) check(cond, #cond, __LINE__)
static void check(bool ok, const char *what, int line) {
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, what);
}

static void on_tx(void *ctx, uint8_t b) {
    (void)ctx;
    if (tx_len < sizeof tx) tx[tx_len++] = (char)b;
}

/* A fresh machine with the program at the start of RAM. The trap handler is
 * an endless loop. */
static void setup(const uint32_t *code, unsigned n) {
    memset(ram, 0, RAM_SIZE);
    rv_init(&m, ram, RAM_SIZE, on_tx, NULL);
    m.mtvec = RV_RAM_BASE + HANDLER;
    tx_len = 0;
    rv_store(&m, m.mtvec, 4, 0x0000006f); /* j . */
    for (unsigned i = 0; i < n; i++) rv_store(&m, RV_RAM_BASE + 4 * i, 4, code[i]);
}

static bool trapped(uint32_t cause, uint32_t tval) {
    return m.traps == 1 && m.mcause == cause && m.mtval == tval &&
           m.mepc == RV_RAM_BASE && m.pc == RV_RAM_BASE + HANDLER &&
           m.minstret == 0;
}

/* One instruction with x1 = a and x2 = b; x3 is the usual destination. */
static void one(uint32_t inst, uint32_t a, uint32_t b) {
    setup(&inst, 1);
    m.x[1] = a;
    m.x[2] = b;
    m.x[3] = 0x1234;
    rv_run(&m, 1);
}

static void test_illegal(void) {
    static const uint32_t bad[] = {
        0x00000000, 0xffffffff,
        0x00000001,             /* compressed nop */
        0x0000b183, 0x0000e183, /* ld, lwu: RV64 only */
        0x0000f183,             /* load, funct3 7 */
        0x0020b023,             /* sd */
        0x0000901f,             /* no such opcode */
        0x00009067,             /* jalr, funct3 1 */
        0x0020a063, 0x0020b063, /* branch, funct3 2 and 3 */
        0x02009193, 0x02105193, /* slli and srli by 32 */
        0x402091b3, 0x042081b3, /* sll with sub's funct7, unknown funct7 */
        0x0000200f,             /* fence, funct3 2 */
        0x1020a1af,             /* lr.w with rs2 */
        0x0020b1af,             /* amoadd.d */
        0x2820a1af,             /* unassigned amo */
        0x0000a187, 0x002081d3, /* flw, fadd.s: no F */
        0x0000001b,             /* addiw: RV64 only */
        0x10200073, 0x12000073, /* sret, sfence.vma: no S-mode */
        0x000000f3,             /* ecall with rd */
        0x0000c073,             /* system, funct3 4 */
        0x180021f3,             /* satp: does not exist */
        0x7c0021f3,             /* custom CSR */
        0x306021f3,             /* mcounteren: no U-mode */
        0xf1409073,             /* write to mhartid */
        0xc0009073,             /* write to cycle */
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        one(bad[i], RV_RAM_BASE, 0);
        bool ok = trapped(RV_EXC_ILLEGAL, bad[i]) && m.x[3] == 0x1234;
        if (!ok) printf("instruction 0x%08x: ", (unsigned)bad[i]);
        CHECK(ok);
    }
}

static void test_bounds(void) {
    static const struct { uint32_t inst, size; } loads[] = {
        {0x00008183, 1}, {0x00009183, 2}, {0x0000a183, 4}, {0x0000c183, 1}, {0x0000d183, 2},
    }, stores[] = {
        {0x00208023, 1}, {0x00209023, 2}, {0x0020a023, 4},
    };
    const uint32_t end = RV_RAM_BASE + RAM_SIZE;

    for (unsigned i = 0; i < 5; i++) {
        uint32_t size = loads[i].size;
        const uint32_t bad[] = {end - size + 1, end, RV_RAM_BASE - 1, 0, 0xffffffff, 0x40000000};
        one(loads[i].inst, end - size, 0);
        CHECK(m.traps == 0 && m.x[3] == 0);
        for (unsigned k = 0; k < 6; k++) {
            one(loads[i].inst, bad[k], 0);
            CHECK(trapped(RV_EXC_LOAD_FAULT, bad[k]) && m.x[3] == 0x1234);
        }
    }
    for (unsigned i = 0; i < 3; i++) {
        uint32_t size = stores[i].size;
        const uint32_t bad[] = {end - size + 1, end, RV_RAM_BASE - 1, 0, 0xffffffff, 0x40000000};
        one(stores[i].inst, end - size, 0xa5a5a5a5);
        CHECK(m.traps == 0 && ram[RAM_SIZE - 1] == 0xa5 && ram[RAM_SIZE - size - 1] == 0);
        for (unsigned k = 0; k < 6; k++) {
            one(stores[i].inst, bad[k], 0xa5a5a5a5);
            CHECK(trapped(RV_EXC_STORE_FAULT, bad[k]) && ram[RAM_SIZE - 1] == 0);
        }
    }

    /* atomics: misaligned, outside RAM, and on a device */
    one(0x1000a1af, RV_RAM_BASE + 2, 0);
    CHECK(trapped(RV_EXC_LOAD_MISALIGNED, RV_RAM_BASE + 2));
    one(0x0020a1af, RV_RAM_BASE + 2, 0);
    CHECK(trapped(RV_EXC_STORE_MISALIGNED, RV_RAM_BASE + 2));
    one(0x1000a1af, end, 0);
    CHECK(trapped(RV_EXC_LOAD_FAULT, end));
    one(0x1820a1af, end, 0);
    CHECK(trapped(RV_EXC_STORE_FAULT, end));
    one(0x0020a1af, RV_CLINT_BASE + 0x4000, 0);
    CHECK(trapped(RV_EXC_STORE_FAULT, RV_CLINT_BASE + 0x4000));

    /* devices take only their own access size */
    one(0x0000a183, RV_UART_BASE, 0);
    CHECK(trapped(RV_EXC_LOAD_FAULT, RV_UART_BASE));
    one(0x00208023, RV_CLINT_BASE, 0);
    CHECK(trapped(RV_EXC_STORE_FAULT, RV_CLINT_BASE));

    /* jumps: a misaligned target traps on the jump, a bad one on the fetch */
    one(0x000081e7, RV_RAM_BASE + 2, 0);
    CHECK(trapped(RV_EXC_FETCH_MISALIGNED, RV_RAM_BASE + 2) && m.x[3] == 0x1234);
    one(0x000081e7, 0x40000000, 0);
    CHECK(m.traps == 0 && m.pc == 0x40000000 && m.x[3] == RV_RAM_BASE + 4);
    rv_run(&m, 1);
    CHECK(m.mcause == RV_EXC_FETCH_FAULT && m.mepc == 0x40000000 && m.mtval == 0x40000000);

    /* running off the end of RAM */
    setup(NULL, 0);
    m.pc = end - 4;
    rv_store(&m, end - 4, 4, 0x00000013);
    rv_run(&m, 2);
    CHECK(m.mcause == RV_EXC_FETCH_FAULT && m.mepc == end);
}

static void test_arithmetic_edges(void) {
    one(0x0220c1b3, 0x80000000, 0xffffffff); CHECK(m.x[3] == 0x80000000); /* div */
    one(0x0220e1b3, 0x80000000, 0xffffffff); CHECK(m.x[3] == 0);          /* rem */
    one(0x0220c1b3, 7, 0);                   CHECK(m.x[3] == 0xffffffff);
    one(0x0220f1b3, 7, 0);                   CHECK(m.x[3] == 7);          /* remu */
    one(0x022091b3, 0x80000000, 0x80000000); CHECK(m.x[3] == 0x40000000); /* mulh */
    one(0x0220a1b3, 0xffffffff, 0xffffffff); CHECK(m.x[3] == 0xffffffff); /* mulhsu */
    one(0x00508013, 1, 0);                   CHECK(m.x[0] == 0); /* addi x0, x1, 5 */
}

static void test_interrupts(void) {
    static const uint32_t wfi[] = {0x10500073, 0x00000013, 0x00000013};
    const uint32_t handler = RV_RAM_BASE + HANDLER;

    setup(wfi, 3); /* sleeps until the timer fires */
    m.mie = RV_IRQ_TIMER;
    m.mie_bit = true;
    m.mtimecmp = 100;
    CHECK(rv_run(&m, 10) == RV_WAITING && m.steps == 1);
    rv_set_time(&m, 99);
    CHECK(rv_run(&m, 10) == RV_WAITING && m.steps == 1);
    rv_set_time(&m, 100);
    CHECK(rv_run(&m, 1) == RV_RUNNING);
    CHECK(m.mcause == 0x80000007 && m.mepc == RV_RAM_BASE + 4 && m.pc == handler);
    CHECK(!m.mie_bit && m.mpie_bit && m.traps == 1);
    rv_run(&m, 10); /* not again while MIE is off */
    CHECK(m.traps == 1);

    setup(wfi, 3); /* globally disabled: wakes up but does not trap */
    m.mie = RV_IRQ_TIMER;
    m.mtimecmp = 0;
    rv_run(&m, 2);
    CHECK(m.traps == 0 && m.pc == RV_RAM_BASE + 8);

    setup(wfi, 3); /* vectored, software before timer */
    m.mie = RV_IRQ_TIMER | RV_IRQ_SOFT;
    m.mie_bit = true;
    m.mtvec = handler | 1;
    m.mtimecmp = 0;
    rv_store(&m, RV_CLINT_BASE, 4, 1);
    rv_store(&m, handler + 12, 4, 0x0000006f);
    rv_run(&m, 1);
    CHECK(m.mcause == 0x80000003 && m.pc == handler + 12);

    setup(NULL, 0); /* the guest can move the clock, the host keeps it going */
    rv_set_time(&m, 1000);
    rv_store(&m, RV_CLINT_BASE + 0xbff8, 4, 5);
    rv_set_time(&m, 1010);
    CHECK(m.mtime == 15);
}

static void test_devices(void) {
    uint32_t v = 0;
    setup(NULL, 0);
    rv_store(&m, RV_UART_BASE, 1, 'A');
    CHECK(tx_len == 1 && tx[0] == 'A');
    rv_store(&m, RV_UART_BASE + 3, 1, 0x80); /* divisor latch: not sent */
    rv_store(&m, RV_UART_BASE, 1, 'B');
    CHECK(tx_len == 1 && rv_load(&m, RV_UART_BASE, 1, &v) && v == 'B');
    rv_store(&m, RV_UART_BASE + 3, 1, 3);

    CHECK(rv_load(&m, RV_UART_BASE + 5, 1, &v) && v == 0x60);
    for (int i = 0; i < RV_UART_FIFO; i++) CHECK(rv_uart_rx(&m, (uint8_t)i));
    CHECK(!rv_uart_rx(&m, 99));
    CHECK(rv_load(&m, RV_UART_BASE + 5, 1, &v) && v == 0x61);
    for (uint32_t i = 0; i < RV_UART_FIFO; i++)
        CHECK(rv_load(&m, RV_UART_BASE, 1, &v) && v == i);
    CHECK(rv_load(&m, RV_UART_BASE + 5, 1, &v) && v == 0x60);

    one(0x0020a023, RV_TEST_BASE, 0x5555);
    CHECK(m.status == RV_POWEROFF && m.exit_code == 0);
    CHECK(rv_run(&m, 5) == RV_POWEROFF && m.steps == 1);
    one(0x0020a023, RV_TEST_BASE, 7u << 16 | 0x3333);
    CHECK(m.status == RV_POWEROFF && m.exit_code == 7);
    one(0x0020a023, RV_TEST_BASE, 0x7777);
    CHECK(m.status == RV_RESET);
}

static void test_lockup(void) {
    setup(NULL, 0); /* illegal instruction, and the handler is outside RAM */
    m.mtvec = 0;
    CHECK(rv_run(&m, 1000) == RV_LOCKUP && m.steps == 2);
}

static void put(uint8_t *p, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static const char *load(const uint8_t *file, size_t len) {
    /* an exact-size heap copy lets sanitizers see reads past the end */
    uint8_t *copy = malloc(len ? len : 1);
    uint32_t v;
    if (!copy) exit(1);
    if (len) memcpy(copy, file, len);
    setup(NULL, 0);
    const char *err = rv_load_elf(&m, copy, len);
    rv_elf_symbol(copy, len, "tohost", &v);
    free(copy);
    return err;
}

static void test_elf(void) {
    uint8_t good[96] = {0x7f, 'E', 'L', 'F', 1, 1, 1}, f[96];
    put(good + 16, 2, 2);                /* executable */
    put(good + 18, 243, 2);              /* RISC-V */
    put(good + 24, RV_RAM_BASE + 16, 4); /* entry */
    put(good + 28, 52, 4);               /* program headers */
    put(good + 42, 32, 2);
    put(good + 44, 1, 2);
    put(good + 52, 1, 4);                /* PT_LOAD */
    put(good + 56, 84, 4);               /* offset */
    put(good + 64, RV_RAM_BASE + 16, 4); /* physical address */
    put(good + 68, 12, 4);               /* bytes in the file */
    put(good + 72, 100, 4);              /* bytes in memory */
    put(good + 84, 0x11223344, 4);

    CHECK(load(good, 96) == NULL && m.pc == RV_RAM_BASE + 16);
    CHECK(ram[16] == 0x44 && ram[19] == 0x11);

    for (size_t n = 0; n < 96; n++) CHECK(load(good, n) != NULL);
#define DAMAGED(off, v, bytes) \
    (memcpy(f, good, 96), put(f + (off), v, bytes), load(f, 96) != NULL)
    CHECK(DAMAGED(4, 2, 1));                /* 64-bit */
    CHECK(DAMAGED(18, 62, 2));              /* x86 */
    CHECK(DAMAGED(24, RV_RAM_BASE + 2, 4)); /* misaligned entry */
    CHECK(DAMAGED(24, 0, 4));               /* entry outside RAM */
    CHECK(DAMAGED(28, 0xfffffff0, 4));
    CHECK(DAMAGED(44, 0xffff, 2));
    CHECK(DAMAGED(56, 0xffffffff, 4));
    CHECK(DAMAGED(64, 0, 4));               /* segment outside RAM */
    CHECK(DAMAGED(64, RV_RAM_BASE + RAM_SIZE - 99, 4));
    CHECK(DAMAGED(68, 101, 4));             /* more in the file than in memory */
    CHECK(DAMAGED(72, 0xffffffff, 4));
}

int main(void) {
    ram = malloc(RAM_SIZE);
    if (!ram) return 1;
    test_illegal();
    test_bounds();
    test_arithmetic_edges();
    test_interrupts();
    test_devices();
    test_lockup();
    test_elf();
    free(ram);
    printf("core tests: %d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}

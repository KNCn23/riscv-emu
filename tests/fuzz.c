/* Runs random programs and damaged ELF files. The only thing under test is
 * that the emulator survives and its state stays sane; build it with
 * sanitizers to make that meaningful. usage: fuzz [rounds] [seed] */
#include "../src/rv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RAM_SIZE = 8192, STEPS = 2000 };

static uint32_t state;
static uint32_t rnd(void) { /* xorshift32 */
    state ^= state << 13;
    state ^= state >> 17;
    return state ^= state << 5;
}

/* Mostly real opcodes, or nearly every random word would be illegal. */
static uint32_t random_inst(void) {
    static const uint8_t opcodes[] = {0x37, 0x17, 0x6f, 0x67, 0x63, 0x03,
                                      0x23, 0x13, 0x33, 0x0f, 0x2f, 0x73};
    static const uint16_t csrs[] = {0x300, 0x301, 0x304, 0x305, 0x320, 0x340, 0x341, 0x342,
                                    0x343, 0x344, 0xb00, 0xb02, 0xb80, 0xb82, 0xc01, 0xf14};
    if (rnd() % 16 == 0) return rnd();
    uint32_t i = (rnd() & ~0x7fu) | opcodes[rnd() % sizeof opcodes];
    switch (i & 0x7f) {
    case 0x33: i &= 0x03ffffff; break;             /* base or M */
    case 0x2f: i = (i & ~0x7000u) | 0x2000; break; /* word-sized */
    case 0x73:
        if (rnd() % 4) i = (i & 0xfffff) | (uint32_t)csrs[rnd() % 16] << 20;
        else i = rnd() & 1 ? 0x30200073 : 0x10500073;
        break;
    }
    return i;
}

static uint32_t random_reg(void) {
    static const uint32_t bases[] = {RV_RAM_BASE, RV_RAM_BASE + RAM_SIZE, RV_UART_BASE,
                                     RV_CLINT_BASE, RV_CLINT_BASE + 0x4000,
                                     RV_CLINT_BASE + 0xbff8, RV_TEST_BASE, 0};
    uint32_t r = rnd();
    if (r % 4 == 0) return rnd();
    if (r % 4 == 1) return bases[rnd() % 8] + rnd() % 64 - 32;
    return RV_RAM_BASE + (rnd() % RAM_SIZE & ~3u);
}

static void bad(const char *what, uint32_t seed) {
    printf("FAIL %s (seed %u)\n", what, (unsigned)seed);
    exit(1);
}

static uint64_t run_program(uint8_t *ram, uint32_t seed) {
    static rv_machine m;
    rv_init(&m, ram, RAM_SIZE, NULL, NULL);
    for (uint32_t a = 0; a < RAM_SIZE; a += 4)
        rv_store(&m, RV_RAM_BASE + a, 4, random_inst());
    for (int i = 1; i < 32; i++) m.x[i] = random_reg();
    m.mtvec = RV_RAM_BASE + (rnd() % RAM_SIZE & ~3u);
    m.mtimecmp = rnd() % 4000;

    while (m.steps < STEPS) {
        uint64_t before = m.steps;
        rv_set_time(&m, m.steps);
        rv_uart_rx(&m, (uint8_t)rnd());
        rv_status st = rv_run(&m, 1 + rnd() % 100);
        if (m.x[0] != 0) bad("x0 changed", seed);
        if (m.pc & 3) bad("misaligned pc", seed);
        if (m.rx_len > RV_UART_FIFO || m.rx_head >= RV_UART_FIFO) bad("FIFO", seed);
        if (st > RV_WAITING || m.steps == before) break;
    }
    return m.minstret < m.steps ? m.minstret : 0; /* unless the guest set it */
}

/* A valid ELF header, then noise, cut off at a random length. */
static bool load_noise(uint8_t *ram) {
    static const uint8_t head[20] = {0x7f, 'E', 'L', 'F', 1, 1, 1, 0, 0,   0,
                                     0,    0,   0,   0,   0, 0, 2, 0, 243, 0};
    static rv_machine m;
    uint8_t noise[400];
    size_t len = rnd() % sizeof noise;
    uint32_t v;
    for (size_t i = 0; i < sizeof noise; i++) {
        /* mostly small 32-bit numbers */
        bool zero = i % 4 ? rnd() % 32 : rnd() % 3 == 0;
        noise[i] = zero ? 0 : rnd() % 128;
    }
    memcpy(noise, head, sizeof head);
    if (rnd() % 4) { /* usually with tables that start inside the file */
        static const uint8_t high_bytes[] = {29, 30, 31, 33, 34, 35, 43, 45, 47, 49};
        for (size_t i = 0; i < sizeof high_bytes; i++) noise[high_bytes[i]] = 0;
        noise[28] = noise[32] = 52;
        noise[42] = 32;
        noise[46] = 40;
        noise[44] = noise[48] = rnd() % 4;
        noise[52] = rnd() & 1;       /* first segment: PT_LOAD */
        noise[56] = 2 * (rnd() & 1); /* first section: SHT_SYMTAB */
        noise[67] = 0x80;
    }
    uint8_t *file = malloc(len ? len : 1); /* exact size, for the sanitizer */
    if (!file) exit(1);
    memcpy(file, noise, len);
    rv_init(&m, ram, RAM_SIZE, NULL, NULL);
    rv_load_elf(&m, file, len);
    bool found = rv_elf_symbol(file, len, "", &v);
    free(file);
    return found;
}

int main(int argc, char **argv) {
    unsigned long rounds = argc > 1 ? strtoul(argv[1], NULL, 10) : 3000;
    uint32_t seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1;
    unsigned long long retired = 0;
    unsigned long symbols = 0;
    uint8_t *ram = malloc(RAM_SIZE);
    if (!ram) return 1;

    for (unsigned long r = 0; r < rounds; r++, seed++) {
        state = seed * 2654435761u | 1;
        retired += run_program(ram, seed);
        symbols += load_noise(ram);
    }
    free(ram);
    printf("fuzz: %lu programs (%llu instructions completed), %lu ELF files "
           "(%lu got as far as the symbols)\n", rounds, retired, rounds, symbols);
    return 0;
}

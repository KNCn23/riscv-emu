/* Runs riscv-tests executables. Each one checks itself and writes its verdict
 * to the symbol "tohost": 1 for a pass, 2n+1 if its test case n failed. */
#include "../src/rv.h"

#include <stdio.h>
#include <string.h>

enum { RAM_SIZE = 1 << 20, MAX_STEPS = 1000000, SLICE = 100 };

static uint8_t ram[RAM_SIZE], file[1 << 20];

static const char *run(const char *path) {
    static char msg[80];
    static rv_machine m;
    FILE *f = fopen(path, "rb");
    if (!f) return "cannot open";
    size_t len = fread(file, 1, sizeof file, f);
    fclose(f);

    uint32_t tohost, verdict = 0;
    memset(ram, 0, sizeof ram);
    rv_init(&m, ram, RAM_SIZE, NULL, NULL);
    const char *err = rv_load_elf(&m, file, len);
    if (err) return err;
    if (!rv_elf_symbol(file, len, "tohost", &tohost)) return "no tohost symbol";

    while (m.steps < MAX_STEPS) {
        rv_status st = rv_run(&m, SLICE);
        rv_set_time(&m, m.steps);
        if (!rv_load(&m, tohost, 4, &verdict)) return "tohost is outside RAM";
        if (verdict == 1) return NULL;
        if (verdict) {
            snprintf(msg, sizeof msg, "test case %u failed", (unsigned)verdict >> 1);
            return msg;
        }
        if (st != RV_RUNNING) return "machine stopped";
    }
    return "no verdict";
}

int main(int argc, char **argv) {
    int failed = 0;
    for (int i = 1; i < argc; i++) {
        const char *err = run(argv[i]);
        if (err) {
            printf("FAIL %s: %s\n", argv[i], err);
            failed++;
        }
    }
    printf("riscv-tests: %d of %d passed\n", argc - 1 - failed, argc - 1);
    return failed || argc < 2;
}

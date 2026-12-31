/* ELF32 loader. The file is not trusted: every offset is checked. */
#include "rv.h"

#include <string.h>

static uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

static bool fits(size_t len, uint32_t off, uint32_t size) {
    return off <= len && size <= len - off;
}

static const char *check_header(const uint8_t *f, size_t len) {
    static const uint8_t magic[6] = {0x7f, 'E', 'L', 'F', 1, 1};
    if (len < 52 || memcmp(f, magic, 4) != 0) return "not an ELF file";
    if (memcmp(f, magic, sizeof magic) != 0) return "not a 32-bit little-endian ELF file";
    if (rd16(f + 18) != 243) return "not a RISC-V file";
    return NULL;
}

const char *rv_load_elf(rv_machine *m, const uint8_t *f, size_t len) {
    const char *err = check_header(f, len);
    if (err) return err;
    if (rd16(f + 16) != 2) return "not an executable";

    uint32_t entry = rd32(f + 24), phoff = rd32(f + 28);
    uint32_t phsize = rd16(f + 42), phnum = rd16(f + 44);
    if (phsize < 32 || !fits(len, phoff, phsize * phnum))
        return "damaged program headers";

    for (uint32_t i = 0; i < phnum; i++) {
        const uint8_t *ph = f + phoff + i * phsize;
        uint32_t off = rd32(ph + 4), paddr = rd32(ph + 12);
        uint32_t filesz = rd32(ph + 16), memsz = rd32(ph + 20);
        if (rd32(ph) != 1 || memsz == 0) continue; /* PT_LOAD only */
        if (filesz > memsz || !fits(len, off, filesz))
            return "damaged segment";
        if (!rv_in_ram(m, paddr, memsz)) return "segment does not fit in RAM";
        uint8_t *dst = m->ram + (paddr - RV_RAM_BASE);
        if (filesz) memcpy(dst, f + off, filesz);
        memset(dst + filesz, 0, memsz - filesz);
    }
    if ((entry & 3) || !rv_in_ram(m, entry, 4)) return "bad entry point";
    m->pc = entry;
    return NULL;
}

bool rv_elf_symbol(const uint8_t *f, size_t len, const char *name,
                   uint32_t *value) {
    if (check_header(f, len)) return false;
    uint32_t shoff = rd32(f + 32), shsize = rd16(f + 46), shnum = rd16(f + 48);
    if (shsize < 40 || !fits(len, shoff, shsize * shnum)) return false;

    for (uint32_t i = 0; i < shnum; i++) {
        const uint8_t *sh = f + shoff + i * shsize;
        uint32_t link = rd32(sh + 24);
        if (rd32(sh + 4) != 2 || link >= shnum) continue; /* SHT_SYMTAB */
        const uint8_t *str = f + shoff + link * shsize;
        uint32_t symoff = rd32(sh + 16), symsize = rd32(sh + 20);
        uint32_t stroff = rd32(str + 16), strsize = rd32(str + 20);
        if (!fits(len, symoff, symsize) || !fits(len, stroff, strsize)) continue;
        for (uint32_t s = 0; s + 16 <= symsize; s += 16) {
            uint32_t n = rd32(f + symoff + s);
            size_t want = strlen(name) + 1;
            if (n < strsize && want <= strsize - n &&
                memcmp(f + stroff + n, name, want) == 0) {
                *value = rd32(f + symoff + s + 4);
                return true;
            }
        }
    }
    return false;
}

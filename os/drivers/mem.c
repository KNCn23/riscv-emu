#include "mem.h"
#include "riscv.h"

extern u8 _image_start[], _image_end[], _heap_start[], _heap_end[];
static u32 used;

void *kmalloc(u32 size) {
    void *p = NULL;
    u32 irq = irq_save();
    if (size <= kheap_total() - used) {
        p = _heap_start + used;
        used += (size + 15) & ~15u;
    }
    irq_restore(irq);
    return p;
}

u32 kheap_used(void)  { return used; }
u32 kheap_total(void) { return (u32)(_heap_end - _heap_start); }
u32 kimage_size(void) { return (u32)(_image_end - _image_start); }

/* The compiler may call these for struct copies and initialisers. */
void *memset(void *d, int c, u32 n) {
    volatile u8 *p = d;
    while (n--) *p++ = (u8)c;
    return d;
}
void *memcpy(void *d, const void *s, u32 n) {
    volatile u8 *p = d;
    const u8 *q = s;
    while (n--) *p++ = *q++;
    return d;
}

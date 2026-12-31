#ifndef MEM_H
#define MEM_H
#include "types.h"
void *kmalloc(u32 size); /* bump allocator: 16-byte aligned, never freed */
u32   kheap_used(void);
u32   kheap_total(void);
u32   kimage_size(void);
#endif

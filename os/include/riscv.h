#ifndef RISCV_H
#define RISCV_H
#include "types.h"

#define csr_read(name) \
    ({ u32 v_; asm volatile("csrr %0, " #name : "=r"(v_)); v_; })
#define csr_write(name, v) asm volatile("csrw " #name ", %0" :: "r"(v))
#define csr_set(name, v)   asm volatile("csrs " #name ", %0" :: "r"(v))

#define MSTATUS_MIE  (1u << 3)
#define MSTATUS_MPIE (1u << 7)
#define MSTATUS_MPP  (3u << 11)
#define MIE_MTIE     (1u << 7)

/* Critical sections: returns the old state, so they nest. */
static inline u32 irq_save(void) {
    u32 old;
    asm volatile("csrrci %0, mstatus, 8" : "=r"(old) :: "memory");
    return old & MSTATUS_MIE;
}
static inline void irq_restore(u32 old) {
    asm volatile("csrs mstatus, %0" :: "r"(old) : "memory");
}
#endif

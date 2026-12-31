#ifndef TIMER_H
#define TIMER_H
#include "types.h"
#define TIMER_HZ     10000000u /* mtime frequency on QEMU virt */
#define TICKS_PER_S  100u      /* scheduler ticks: one every 10 ms */
void timer_init(void);
void timer_rearm(void); /* schedule the next tick */
u32  timer_ms(void);    /* since boot */
#endif

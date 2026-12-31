/* Host terminal: raw keyboard input and a sleep that input can cut short. */
#ifndef TERM_H
#define TERM_H

#include <stdint.h>

void     term_open(void);       /* raw mode if stdin is a terminal; undone at exit */
int      term_is_tty(void);
int      term_read(int wait_ms); /* a byte, -1: nothing yet, -2: end of input */
uint64_t term_now_us(void);     /* monotonic clock */

#endif

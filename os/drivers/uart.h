#ifndef UART_H
#define UART_H
#include "types.h"
void uart_init(void);
void uart_putc(char c);
int  uart_getc(void); /* -1 if nothing has arrived */
void uart_puts(const char *s);
void uart_print_dec(u32 v);
void uart_print_hex(u32 v);
void uart_puts_padded(const char *s, int width);
void uart_print_dec_padded(u32 v, int width);
#endif

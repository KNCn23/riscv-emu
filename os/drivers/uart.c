/* 16550 UART, polled. */
#include "uart.h"

#define UART ((volatile u8 *)0x10000000)
enum { DATA = 0, IER = 1, FCR = 2, LCR = 3, LSR = 5 };

void uart_init(void) {
    UART[IER] = 0;    /* no interrupts */
    UART[LCR] = 0x03; /* 8 data bits, no parity, 1 stop bit */
    UART[FCR] = 0x01; /* FIFO on */
}

void uart_putc(char c) {
    if (c == '\n') uart_putc('\r');
    while (!(UART[LSR] & 0x20)) {}
    UART[DATA] = (u8)c;
}

int uart_getc(void) {
    return UART[LSR] & 0x01 ? UART[DATA] : -1;
}

void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

static int format_dec(u32 v, char *buf) { /* least significant digit first */
    int n = 0;
    do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    return n;
}

void uart_print_dec(u32 v) { uart_print_dec_padded(v, 0); }

void uart_print_dec_padded(u32 v, int width) {
    char buf[10];
    int n = format_dec(v, buf);
    for (int i = n; i--;) uart_putc(buf[i]);
    for (; n < width; n++) uart_putc(' ');
}

void uart_print_hex(u32 v) {
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4)
        uart_putc("0123456789abcdef"[(v >> shift) & 15]);
}

void uart_puts_padded(const char *s, int width) {
    for (; *s; width--) uart_putc(*s++);
    for (; width > 0; width--) uart_putc(' ');
}

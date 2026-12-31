/* riscv-emu core: an RV32IMA machine with M-mode, a CLINT, a 16550 UART and a
 * power-off device, at the addresses of QEMU's "virt" board.
 *
 * Nothing in cpu.c, bus.c or elf.c touches the operating system: no files, no clock, no
 * malloc. The host (src/main.c today, a browser page later) owns the RAM,
 * tells the machine what time it is and moves bytes in and out of the UART. */
#ifndef RV_H
#define RV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RV_RAM_BASE    0x80000000u
#define RV_TEST_BASE   0x00100000u /* write here to power off or reset */
#define RV_CLINT_BASE  0x02000000u
#define RV_UART_BASE   0x10000000u
#define RV_TIME_HZ     10000000u   /* mtime runs at 10 MHz */
#define RV_UART_FIFO   16

/* mcause values */
enum {
    RV_EXC_FETCH_MISALIGNED = 0,
    RV_EXC_FETCH_FAULT      = 1,
    RV_EXC_ILLEGAL          = 2,
    RV_EXC_BREAKPOINT       = 3,
    RV_EXC_LOAD_MISALIGNED  = 4,
    RV_EXC_LOAD_FAULT       = 5,
    RV_EXC_STORE_MISALIGNED = 6,
    RV_EXC_STORE_FAULT      = 7,
    RV_EXC_ECALL_M          = 11,
};

/* bits of mie and mip */
#define RV_IRQ_SOFT  (1u << 3)
#define RV_IRQ_TIMER (1u << 7)
#define RV_IRQ_EXT   (1u << 11)

typedef enum {
    RV_RUNNING,  /* used up its instruction budget */
    RV_WAITING,  /* in WFI with no enabled interrupt pending */
    RV_POWEROFF, /* the guest switched itself off; see exit_code */
    RV_RESET,    /* the guest asked for a reset */
    RV_LOCKUP,   /* the first instruction of the trap handler traps, forever */
} rv_status;

typedef struct rv_machine {
    uint32_t x[32];
    uint32_t pc;

    /* CSRs */
    bool     mie_bit, mpie_bit; /* mstatus.MIE and mstatus.MPIE */
    uint32_t mie, mtvec, mscratch, mepc, mcause, mtval, mcountinhibit;
    uint64_t mcycle, minstret;

    /* LR/SC reservation */
    bool     reserved;
    uint32_t reserved_addr;

    /* CLINT */
    bool     msip;
    uint64_t mtime, mtimecmp, mtime_offset;

    /* UART */
    uint8_t  uart_ier, uart_lcr, uart_mcr, uart_scr, uart_dll, uart_dlm;
    bool     uart_fifo_on;
    uint8_t  rx[RV_UART_FIFO];
    unsigned rx_head, rx_len;
    void   (*uart_tx)(void *ctx, uint8_t byte);
    void    *uart_ctx;

    uint8_t *ram;
    uint32_t ram_size;

    rv_status status;
    uint32_t  exit_code; /* valid when status is RV_POWEROFF */
    uint64_t  steps;     /* instructions attempted; the guest cannot change it */
    uint64_t  traps;     /* traps taken, interrupts included */
} rv_machine;

/* cpu.c ------------------------------------------------------------------ */

/* ram_size must be a multiple of 4 between 4 and 0x80000000. The contents of the RAM
 * are left alone. uart_tx may be NULL. */
void rv_init(rv_machine *m, uint8_t *ram, uint32_t ram_size,
             void (*uart_tx)(void *ctx, uint8_t byte), void *uart_ctx);

/* Run at most max_steps instructions. RV_RUNNING and RV_WAITING mean "call
 * again"; the other results are final until rv_init. */
rv_status rv_run(rv_machine *m, uint64_t max_steps);

/* bus.c ------------------------------------------------------------------ */

/* Physical memory access, size 1, 2 or 4. False means access fault. */
bool rv_load(rv_machine *m, uint32_t addr, unsigned size, uint32_t *value);
bool rv_store(rv_machine *m, uint32_t addr, unsigned size, uint32_t value);
bool rv_in_ram(const rv_machine *m, uint32_t addr, uint32_t len);

void rv_set_time(rv_machine *m, uint64_t ticks);
uint32_t rv_mip(const rv_machine *m);

/* Offer one input byte to the UART. False: its FIFO is full, try later. */
bool rv_uart_rx(rv_machine *m, uint8_t byte);

/* elf.c ------------------------------------------------------------------ */

/* Copy a 32-bit RISC-V executable into RAM and point pc at its entry.
 * Returns NULL on success, otherwise what is wrong with the file. */
const char *rv_load_elf(rv_machine *m, const uint8_t *file, size_t len);

/* Look a symbol up in the ELF symbol table. */
bool rv_elf_symbol(const uint8_t *file, size_t len, const char *name,
                   uint32_t *value);

#endif

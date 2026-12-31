/* Physical address space: RAM and the memory-mapped devices. */
#include "rv.h"

bool rv_in_ram(const rv_machine *m, uint32_t addr, uint32_t len) {
    uint32_t off = addr - RV_RAM_BASE; /* wraps to a large value below RAM */
    return off < m->ram_size && len <= m->ram_size - off;
}

/* ---- CLINT: software interrupt and timer -------------------------------- */

static uint32_t half(uint64_t v, uint32_t off) {
    return (uint32_t)(off & 4 ? v >> 32 : v);
}

static void set_half(uint64_t *v, uint32_t off, uint32_t value) {
    if (off & 4) *v = (*v & 0xffffffffu) | (uint64_t)value << 32;
    else         *v = (*v & ~(uint64_t)0xffffffffu) | value;
}

static bool clint_load(rv_machine *m, uint32_t off, uint32_t *value) {
    switch (off) {
    case 0x0000: *value = m->msip; return true;
    case 0x4000: case 0x4004: *value = half(m->mtimecmp, off); return true;
    case 0xbff8: case 0xbffc: *value = half(m->mtime, off); return true;
    }
    return false;
}

static bool clint_store(rv_machine *m, uint32_t off, uint32_t value) {
    uint64_t old = m->mtime;
    switch (off) {
    case 0x0000: m->msip = value & 1; return true;
    case 0x4000: case 0x4004: set_half(&m->mtimecmp, off, value); return true;
    case 0xbff8: case 0xbffc:
        set_half(&m->mtime, off, value);
        m->mtime_offset += m->mtime - old;
        return true;
    }
    return false;
}

void rv_set_time(rv_machine *m, uint64_t ticks) {
    m->mtime = ticks + m->mtime_offset;
}

uint32_t rv_mip(const rv_machine *m) {
    return (m->msip ? RV_IRQ_SOFT : 0) |
           (m->mtime >= m->mtimecmp ? RV_IRQ_TIMER : 0);
}

/* ---- 16550 UART, polled: there is no interrupt controller to wire it to -- */

enum { LSR_DATA_READY = 0x01, LSR_TX_IDLE = 0x60, LCR_DLAB = 0x80 };

bool rv_uart_rx(rv_machine *m, uint8_t byte) {
    if (m->rx_len == RV_UART_FIFO) return false;
    m->rx[(m->rx_head + m->rx_len++) % RV_UART_FIFO] = byte;
    return true;
}

static uint8_t uart_load(rv_machine *m, uint32_t off) {
    bool dlab = m->uart_lcr & LCR_DLAB;
    switch (off) {
    case 0:
        if (dlab) return m->uart_dll;
        if (m->rx_len == 0) return 0;
        uint8_t byte = m->rx[m->rx_head];
        m->rx_head = (m->rx_head + 1) % RV_UART_FIFO;
        m->rx_len--;
        return byte;
    case 1: return dlab ? m->uart_dlm : m->uart_ier;
    case 2: return m->uart_fifo_on ? 0xc1 : 0x01; /* no interrupt pending */
    case 3: return m->uart_lcr;
    case 4: return m->uart_mcr;
    case 5: return LSR_TX_IDLE | (m->rx_len ? LSR_DATA_READY : 0);
    case 6: return 0xb0; /* carrier, data set ready, clear to send */
    default: return m->uart_scr;
    }
}

static void uart_store(rv_machine *m, uint32_t off, uint8_t value) {
    bool dlab = m->uart_lcr & LCR_DLAB;
    switch (off) {
    case 0:
        if (dlab) m->uart_dll = value;
        else if (m->uart_tx) m->uart_tx(m->uart_ctx, value);
        break;
    case 1:
        if (dlab) m->uart_dlm = value;
        else m->uart_ier = value & 0x0f;
        break;
    case 2:
        m->uart_fifo_on = value & 1;
        if (value & 2) m->rx_len = 0;
        break;
    case 3: m->uart_lcr = value; break;
    case 4: m->uart_mcr = value & 0x1f; break;
    case 7: m->uart_scr = value; break;
    }
}

/* ---- power-off device --------------------------------------------------- */

static void test_store(rv_machine *m, uint32_t value) {
    switch (value & 0xffff) {
    case 0x3333: m->status = RV_POWEROFF; m->exit_code = value >> 16; break;
    case 0x5555: m->status = RV_POWEROFF; m->exit_code = 0; break;
    case 0x7777: m->status = RV_RESET; break;
    }
}

/* ---- dispatch ----------------------------------------------------------- */

bool rv_load(rv_machine *m, uint32_t addr, unsigned size, uint32_t *value) {
    if (rv_in_ram(m, addr, size)) {
        const uint8_t *p = m->ram + (addr - RV_RAM_BASE);
        uint32_t v = 0;
        for (unsigned i = 0; i < size; i++) v |= (uint32_t)p[i] << (8 * i);
        *value = v;
        return true;
    }
    if (addr - RV_UART_BASE < 8 && size == 1) {
        *value = uart_load(m, addr - RV_UART_BASE);
        return true;
    }
    if (addr - RV_CLINT_BASE < 0x10000 && size == 4)
        return clint_load(m, addr - RV_CLINT_BASE, value);
    if (addr == RV_TEST_BASE && size == 4) {
        *value = 0;
        return true;
    }
    return false;
}

bool rv_store(rv_machine *m, uint32_t addr, unsigned size, uint32_t value) {
    if (rv_in_ram(m, addr, size)) {
        uint8_t *p = m->ram + (addr - RV_RAM_BASE);
        for (unsigned i = 0; i < size; i++) p[i] = (uint8_t)(value >> (8 * i));
        return true;
    }
    if (addr - RV_UART_BASE < 8 && size == 1) {
        uart_store(m, addr - RV_UART_BASE, (uint8_t)value);
        return true;
    }
    if (addr - RV_CLINT_BASE < 0x10000 && size == 4)
        return clint_store(m, addr - RV_CLINT_BASE, value);
    if (addr == RV_TEST_BASE && size == 4) {
        test_store(m, value);
        return true;
    }
    return false;
}

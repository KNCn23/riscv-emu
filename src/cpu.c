/* The hart: fetch, decode, execute, CSRs and traps. RV32IMA + Zicsr +
 * Zifencei + Zicntr, machine mode only. */
#include "rv.h"

#include <string.h>

/* ---- CSRs --------------------------------------------------------------- */

enum { MSTATUS_MIE = 1 << 3, MSTATUS_MPIE = 1 << 7, MSTATUS_MPP = 3 << 11 };

#define MISA_RV32IMA (1u << 30 | 1u << ('I' - 'A') | 1u << ('M' - 'A') | 1u)

static bool csr_read(rv_machine *m, uint32_t csr, uint32_t *v) {
    /* No hardware performance counters beyond cycle and instret. */
    if ((csr >= 0xb03 && csr <= 0xb1f) || (csr >= 0xb83 && csr <= 0xb9f) ||
        (csr >= 0x323 && csr <= 0x33f)) {
        *v = 0;
        return true;
    }
    switch (csr) {
    case 0x300: /* mstatus; MPP always reads as machine mode */
        *v = MSTATUS_MPP | (m->mie_bit ? MSTATUS_MIE : 0) |
             (m->mpie_bit ? MSTATUS_MPIE : 0);
        return true;
    case 0x301: *v = MISA_RV32IMA; return true;
    case 0x304: *v = m->mie; return true;
    case 0x305: *v = m->mtvec; return true;
    case 0x310: *v = 0; return true; /* mstatush */
    case 0x320: *v = m->mcountinhibit; return true;
    case 0x340: *v = m->mscratch; return true;
    case 0x341: *v = m->mepc; return true;
    case 0x342: *v = m->mcause; return true;
    case 0x343: *v = m->mtval; return true;
    case 0x344: *v = rv_mip(m); return true;
    case 0xb00: case 0xc00: *v = (uint32_t)m->mcycle; return true;
    case 0xb80: case 0xc80: *v = (uint32_t)(m->mcycle >> 32); return true;
    case 0xb02: case 0xc02: *v = (uint32_t)m->minstret; return true;
    case 0xb82: case 0xc82: *v = (uint32_t)(m->minstret >> 32); return true;
    case 0xc01: *v = (uint32_t)m->mtime; return true;
    case 0xc81: *v = (uint32_t)(m->mtime >> 32); return true;
    case 0xf11: case 0xf12: case 0xf13: /* vendor, architecture, version */
    case 0xf14: case 0xf15:             /* hart id, configuration pointer */
        *v = 0;
        return true;
    }
    return false;
}

static uint64_t low(uint64_t old, uint32_t v) {
    return (old & ~(uint64_t)0xffffffffu) | v;
}

static uint64_t high(uint64_t old, uint32_t v) {
    return (old & 0xffffffffu) | (uint64_t)v << 32;
}

/* Only called for CSRs that csr_read knows and that are not read-only.
 * Fields that cannot hold a value ignore it, as the specification allows. */
static void csr_write(rv_machine *m, uint32_t csr, uint32_t v) {
    switch (csr) {
    case 0x300:
        m->mie_bit = v & MSTATUS_MIE;
        m->mpie_bit = v & MSTATUS_MPIE;
        break;
    case 0x304: m->mie = v & (RV_IRQ_SOFT | RV_IRQ_TIMER | RV_IRQ_EXT); break;
    case 0x305: m->mtvec = v & ~2u; break; /* direct or vectored */
    case 0x320: m->mcountinhibit = v & 5; break;
    case 0x340: m->mscratch = v; break;
    case 0x341: m->mepc = v & ~3u; break;
    case 0x342: m->mcause = v; break;
    case 0x343: m->mtval = v; break;
    case 0xb00: m->mcycle = low(m->mcycle, v); break;
    case 0xb80: m->mcycle = high(m->mcycle, v); break;
    case 0xb02: m->minstret = low(m->minstret, v); break;
    case 0xb82: m->minstret = high(m->minstret, v); break;
    }
}

/* ---- traps -------------------------------------------------------------- */

static void enter_trap(rv_machine *m, uint32_t cause, uint32_t tval,
                       uint32_t target) {
    m->mepc = m->pc;
    m->mcause = cause;
    m->mtval = tval;
    m->mpie_bit = m->mie_bit;
    m->mie_bit = false;
    m->reserved = false;
    m->pc = target;
    m->traps++;
}

static void exception(rv_machine *m, uint32_t cause, uint32_t tval) {
    uint32_t target = m->mtvec & ~3u;
    /* An exception on the very instruction it leads to repeats forever, since
     * nothing it depends on can change any more. */
    if (m->pc == target) m->status = RV_LOCKUP;
    enter_trap(m, cause, tval, target);
}

static void interrupt(rv_machine *m, uint32_t pending) {
    uint32_t code = pending & RV_IRQ_EXT ? 11 : pending & RV_IRQ_SOFT ? 3 : 7;
    uint32_t target = m->mtvec & ~3u;
    if (m->mtvec & 1) target += 4 * code;
    enter_trap(m, 0x80000000u | code, 0, target);
}

/* ---- execution ---------------------------------------------------------- */

static uint32_t sext(uint32_t v, unsigned bits) {
    uint32_t sign = 1u << (bits - 1);
    return (v ^ sign) - sign;
}

static uint32_t imm_i(uint32_t i) { return sext(i >> 20, 12); }
static uint32_t imm_s(uint32_t i) {
    return sext((i >> 25) << 5 | ((i >> 7) & 31), 12);
}
static uint32_t imm_b(uint32_t i) {
    return sext((i >> 31) << 12 | ((i >> 7) & 1) << 11 |
                ((i >> 25) & 63) << 5 | ((i >> 8) & 15) << 1, 13);
}
static uint32_t imm_j(uint32_t i) {
    return sext((i >> 31) << 20 | ((i >> 12) & 255) << 12 |
                ((i >> 20) & 1) << 11 | ((i >> 21) & 1023) << 1, 21);
}

static uint32_t sra(uint32_t a, unsigned n) {
    return a >> n | (a >> 31 && n ? ~0u << (32 - n) : 0);
}

static bool less(uint32_t a, uint32_t b) { /* signed */
    return (a ^ 0x80000000u) < (b ^ 0x80000000u);
}

static uint32_t muldiv(uint32_t funct3, uint32_t a, uint32_t b) {
    int64_t sa = (int32_t)a, sb = (int32_t)b;
    switch (funct3) {
    case 0: return a * b;
    case 1: return (uint32_t)((uint64_t)(sa * sb) >> 32);
    case 2: return (uint32_t)((uint64_t)(sa * (int64_t)b) >> 32);
    case 3: return (uint32_t)((uint64_t)a * b >> 32);
    /* 64-bit division, so INT_MIN / -1 cannot overflow in C */
    case 4: return b ? (uint32_t)(sa / sb) : ~0u;
    case 5: return b ? a / b : ~0u;
    case 6: return b ? (uint32_t)(sa % sb) : a;
    default: return b ? a % b : a;
    }
}

static bool amo(uint32_t funct5, uint32_t a, uint32_t b, uint32_t *out) {
    switch (funct5) {
    case 0x00: *out = a + b; return true;
    case 0x01: *out = b; return true;
    case 0x04: *out = a ^ b; return true;
    case 0x08: *out = a | b; return true;
    case 0x0c: *out = a & b; return true;
    case 0x10: *out = less(a, b) ? a : b; return true;
    case 0x14: *out = less(a, b) ? b : a; return true;
    case 0x18: *out = a < b ? a : b; return true;
    case 0x1c: *out = a < b ? b : a; return true;
    }
    return false;
}

/* Execute one instruction. Returns false if it raised an exception, in which
 * case it changed no register. */
static bool execute(rv_machine *m, bool *wrote_cycle, bool *wrote_instret) {
    uint32_t inst;
    if (!rv_in_ram(m, m->pc, 4)) {
        exception(m, RV_EXC_FETCH_FAULT, m->pc);
        return false;
    }
    rv_load(m, m->pc, 4, &inst);

    uint32_t rd = (inst >> 7) & 31, funct3 = (inst >> 12) & 7;
    uint32_t rs1 = (inst >> 15) & 31, funct7 = inst >> 25;
    uint32_t a = m->x[rs1], b = m->x[(inst >> 20) & 31];
    uint32_t next = m->pc + 4;
    uint32_t result = 0;
    bool has_result = true;

    switch (inst & 0x7f) {
    case 0x37: result = inst & 0xfffff000u; break;         /* LUI */
    case 0x17: result = m->pc + (inst & 0xfffff000u); break; /* AUIPC */

    case 0x6f: /* JAL */
        result = next;
        next = m->pc + imm_j(inst);
        break;
    case 0x67: /* JALR */
        if (funct3 != 0) goto illegal;
        result = next;
        next = (a + imm_i(inst)) & ~1u;
        break;

    case 0x63: { /* branches */
        bool taken;
        switch (funct3) {
        case 0: taken = a == b; break;
        case 1: taken = a != b; break;
        case 4: taken = less(a, b); break;
        case 5: taken = !less(a, b); break;
        case 6: taken = a < b; break;
        case 7: taken = a >= b; break;
        default: goto illegal;
        }
        if (taken) next = m->pc + imm_b(inst);
        has_result = false;
        break;
    }

    case 0x03: { /* loads */
        uint32_t addr = a + imm_i(inst);
        if (funct3 == 3 || funct3 > 5) goto illegal;
        unsigned size = 1u << (funct3 & 3);
        if (!rv_load(m, addr, size, &result)) {
            exception(m, RV_EXC_LOAD_FAULT, addr);
            return false;
        }
        if (funct3 < 2) result = sext(result, 8 * size);
        break;
    }
    case 0x23: { /* stores */
        uint32_t addr = a + imm_s(inst);
        if (funct3 > 2) goto illegal;
        if (!rv_store(m, addr, 1u << funct3, b)) {
            exception(m, RV_EXC_STORE_FAULT, addr);
            return false;
        }
        has_result = false;
        break;
    }

    case 0x13: /* register-immediate */
        b = imm_i(inst);
        switch (funct3) {
        case 0: result = a + b; break;
        case 1:
            if (funct7 != 0) goto illegal;
            result = a << (b & 31);
            break;
        case 2: result = less(a, b); break;
        case 3: result = a < b; break;
        case 4: result = a ^ b; break;
        case 5:
            if (funct7 == 0) result = a >> (b & 31);
            else if (funct7 == 0x20) result = sra(a, b & 31);
            else goto illegal;
            break;
        case 6: result = a | b; break;
        case 7: result = a & b; break;
        }
        break;

    case 0x33: /* register-register */
        if (funct7 == 1) {
            result = muldiv(funct3, a, b);
        } else if (funct7 == 0) {
            switch (funct3) {
            case 0: result = a + b; break;
            case 1: result = a << (b & 31); break;
            case 2: result = less(a, b); break;
            case 3: result = a < b; break;
            case 4: result = a ^ b; break;
            case 5: result = a >> (b & 31); break;
            case 6: result = a | b; break;
            case 7: result = a & b; break;
            }
        } else if (funct7 == 0x20 && funct3 == 0) {
            result = a - b;
        } else if (funct7 == 0x20 && funct3 == 5) {
            result = sra(a, b & 31);
        } else {
            goto illegal;
        }
        break;

    case 0x0f: /* FENCE and FENCE.I: one hart, no caches, nothing to do */
        if (funct3 > 1) goto illegal;
        has_result = false;
        break;

    case 0x2f: { /* atomics */
        uint32_t funct5 = inst >> 27, old, value;
        if (funct3 != 2) goto illegal;
        if (funct5 == 0x02) { /* LR.W */
            if ((inst >> 20) & 31) goto illegal;
            if (a & 3) {
                exception(m, RV_EXC_LOAD_MISALIGNED, a);
                return false;
            }
            if (!rv_in_ram(m, a, 4)) {
                exception(m, RV_EXC_LOAD_FAULT, a);
                return false;
            }
            rv_load(m, a, 4, &result);
            m->reserved = true;
            m->reserved_addr = a;
            break;
        }
        bool sc = funct5 == 0x03;
        if (!sc && !amo(funct5, 0, 0, &value)) goto illegal;
        if (a & 3) {
            exception(m, RV_EXC_STORE_MISALIGNED, a);
            return false;
        }
        if (!rv_in_ram(m, a, 4)) {
            exception(m, RV_EXC_STORE_FAULT, a);
            return false;
        }
        if (sc) {
            result = !(m->reserved && m->reserved_addr == a);
            if (result == 0) rv_store(m, a, 4, b);
            m->reserved = false;
        } else {
            rv_load(m, a, 4, &old);
            amo(funct5, old, b, &value);
            rv_store(m, a, 4, value);
            result = old;
        }
        break;
    }

    case 0x73: { /* SYSTEM */
        uint32_t csr = inst >> 20;
        if (funct3 == 0) {
            has_result = false;
            switch (inst) {
            case 0x00000073: /* ECALL */
                exception(m, RV_EXC_ECALL_M, 0);
                return false;
            case 0x00100073: /* EBREAK */
                exception(m, RV_EXC_BREAKPOINT, m->pc);
                return false;
            case 0x30200073: /* MRET */
                next = m->mepc;
                m->mie_bit = m->mpie_bit;
                m->mpie_bit = true;
                break;
            case 0x10500073: /* WFI; rv_run does the waiting */
                m->status = RV_WAITING;
                break;
            default: goto illegal;
            }
            break;
        }
        if (funct3 == 4) goto illegal;
        /* The set and clear forms do not write at all when rs1 is x0. */
        bool write = (funct3 & 3) == 1 || rs1 != 0;
        if (!csr_read(m, csr, &result)) goto illegal;
        if (write) {
            uint32_t operand = funct3 & 4 ? rs1 : a;
            if (csr >> 10 == 3) goto illegal; /* read-only */
            if ((funct3 & 3) == 2) operand = result | operand;
            if ((funct3 & 3) == 3) operand = result & ~operand;
            csr_write(m, csr, operand);
            *wrote_cycle = csr == 0xb00 || csr == 0xb80;
            *wrote_instret = csr == 0xb02 || csr == 0xb82;
        }
        break;
    }

    default:
        goto illegal;
    }

    if (next & 3) {
        exception(m, RV_EXC_FETCH_MISALIGNED, next);
        return false;
    }
    if (has_result && rd != 0) m->x[rd] = result;
    m->pc = next;
    return true;

illegal:
    exception(m, RV_EXC_ILLEGAL, inst);
    return false;
}

/* ---- running ------------------------------------------------------------ */

void rv_init(rv_machine *m, uint8_t *ram, uint32_t ram_size,
             void (*uart_tx)(void *ctx, uint8_t byte), void *uart_ctx) {
    memset(m, 0, sizeof *m);
    m->ram = ram;
    m->ram_size = ram_size;
    m->uart_tx = uart_tx;
    m->uart_ctx = uart_ctx;
    m->pc = RV_RAM_BASE;
    m->mtimecmp = UINT64_MAX;
    m->status = RV_RUNNING;
}

rv_status rv_run(rv_machine *m, uint64_t max_steps) {
    if (m->status > RV_WAITING) return m->status;

    for (uint64_t n = 0; n < max_steps; n++) {
        uint32_t pending = rv_mip(m) & m->mie;
        if (m->status == RV_WAITING) {
            if (!pending) return RV_WAITING;
            m->status = RV_RUNNING;
        }
        if (pending && m->mie_bit) interrupt(m, pending);

        /* A counter that the instruction writes keeps the written value. */
        bool wrote_cycle = false, wrote_instret = false;
        bool retired = execute(m, &wrote_cycle, &wrote_instret);
        m->steps++;
        if (!wrote_cycle && !(m->mcountinhibit & 1)) m->mcycle++;
        if (retired && !wrote_instret && !(m->mcountinhibit & 4)) m->minstret++;
        if (m->status > RV_WAITING) break;
    }
    return m->status;
}

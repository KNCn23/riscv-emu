// A disassembler for the instructions riscv-emu runs, and the ELF symbols that
// turn addresses into function names.

export const REGS = ["zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1",
  "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6",
  "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"];

const CSRS = {
  0x300: "mstatus", 0x301: "misa", 0x304: "mie", 0x305: "mtvec", 0x310: "mstatush",
  0x320: "mcountinhibit", 0x340: "mscratch", 0x341: "mepc", 0x342: "mcause", 0x343: "mtval",
  0x344: "mip", 0xb00: "mcycle", 0xb02: "minstret", 0xb80: "mcycleh", 0xb82: "minstreth",
  0xc00: "cycle", 0xc01: "time", 0xc02: "instret", 0xc80: "cycleh", 0xc81: "timeh",
  0xc82: "instreth", 0xf11: "mvendorid", 0xf12: "marchid", 0xf13: "mimpid", 0xf14: "mhartid",
};
const LOADS = ["lb", "lh", "lw", , "lbu", "lhu"];
const STORES = ["sb", "sh", "sw"];
const BRANCHES = ["beq", "bne", , , "blt", "bge", "bltu", "bgeu"];
const ALU = ["add", "sll", "slt", "sltu", "xor", "srl", "or", "and"];
const MUL = ["mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"];
const AMOS = {0: "amoadd", 1: "amoswap", 4: "amoxor", 8: "amoor", 12: "amoand",
  16: "amomin", 20: "amomax", 24: "amominu", 28: "amomaxu"};

export const hex = (v, digits = 8) => (v >>> 0).toString(16).padStart(digits, "0");

// at(address) may give a name for a jump target.
export function disassemble(inst, pc, at = (a) => `0x${hex(a)}`) {
  const f3 = (inst >>> 12) & 7, f7 = inst >>> 25;
  const rd = REGS[(inst >>> 7) & 31], a = REGS[(inst >>> 15) & 31], b = REGS[(inst >>> 20) & 31];
  const immI = inst >> 20, immS = ((inst >> 25) << 5) | ((inst >>> 7) & 31);
  const immB = ((inst >> 31) << 12) | (((inst >>> 7) & 1) << 11) | (((inst >>> 25) & 63) << 5) | (((inst >>> 8) & 15) << 1);
  const immJ = ((inst >> 31) << 20) | (((inst >>> 12) & 255) << 12) | (((inst >>> 20) & 1) << 11) | (((inst >>> 21) & 1023) << 1);
  const target = (offset) => at((pc + offset) >>> 0);
  const illegal = `.word 0x${hex(inst)}`;

  switch (inst & 0x7f) {
    case 0x37: return `lui ${rd}, 0x${(inst >>> 12).toString(16)}`;
    case 0x17: return `auipc ${rd}, 0x${(inst >>> 12).toString(16)}`;
    case 0x6f: return rd === "zero" ? `j ${target(immJ)}` : rd === "ra" ? `jal ${target(immJ)}` : `jal ${rd}, ${target(immJ)}`;
    case 0x67:
      if (f3) return illegal;
      if (rd === "zero" && a === "ra" && immI === 0) return "ret";
      return rd === "zero" && immI === 0 ? `jr ${a}` : `jalr ${rd}, ${immI}(${a})`;
    case 0x63:
      if (!BRANCHES[f3]) return illegal;
      if (b === "zero" && f3 < 2) return `${BRANCHES[f3]}z ${a}, ${target(immB)}`;
      return `${BRANCHES[f3]} ${a}, ${b}, ${target(immB)}`;
    case 0x03: return LOADS[f3] ? `${LOADS[f3]} ${rd}, ${immI}(${a})` : illegal;
    case 0x23: return STORES[f3] ? `${STORES[f3]} ${b}, ${immS}(${a})` : illegal;
    case 0x13:
      if (f3 === 1) return f7 === 0 ? `slli ${rd}, ${a}, ${immI & 31}` : illegal;
      if (f3 === 5) return f7 === 0 ? `srli ${rd}, ${a}, ${immI & 31}` : f7 === 32 ? `srai ${rd}, ${a}, ${immI & 31}` : illegal;
      if (inst === 0x13) return "nop";
      if (f3 === 0 && a === "zero") return `li ${rd}, ${immI}`;
      if (f3 === 0 && immI === 0) return `mv ${rd}, ${a}`;
      return `${f3 === 3 ? "sltiu" : `${ALU[f3]}i`} ${rd}, ${a}, ${immI}`;
    case 0x33: {
      const name = f7 === 1 ? MUL[f3] : f7 === 0 ? ALU[f3] : f7 === 32 && f3 === 0 ? "sub" : f7 === 32 && f3 === 5 ? "sra" : null;
      return name ? `${name} ${rd}, ${a}, ${b}` : illegal;
    }
    case 0x0f: return f3 === 0 ? "fence" : f3 === 1 ? "fence.i" : illegal;
    case 0x2f: {
      const f5 = inst >>> 27;
      if (f3 !== 2) return illegal;
      if (f5 === 2) return b === "zero" ? `lr.w ${rd}, (${a})` : illegal;
      if (f5 === 3) return `sc.w ${rd}, ${b}, (${a})`;
      return AMOS[f5] ? `${AMOS[f5]}.w ${rd}, ${b}, (${a})` : illegal;
    }
    case 0x73: {
      if (f3 === 0) return {0x73: "ecall", 0x100073: "ebreak", 0x30200073: "mret", 0x10500073: "wfi"}[inst] ?? illegal;
      if (f3 === 4) return illegal;
      const csr = CSRS[inst >>> 20] ?? `0x${hex(inst >>> 20, 3)}`;
      const operand = f3 & 4 ? String((inst >>> 15) & 31) : a;
      const op = ["", "csrrw", "csrrs", "csrrc"][f3 & 3] + (f3 & 4 ? "i" : "");
      if ((f3 & 3) === 2 && a === "zero") return `csrr ${rd}, ${csr}`;
      return rd === "zero" ? `${op.replace("rr", "r")} ${csr}, ${operand}` : `${op} ${rd}, ${csr}, ${operand}`;
    }
  }
  return illegal;
}

// Code symbols of a 32-bit ELF file, sorted by address.
export function codeSymbols(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = (o) => v.getUint16(o, true), u32 = (o) => v.getUint32(o, true);
  const section = (i) => u32(32) + i * u16(46);
  const symbols = [];
  for (let i = 0; i < u16(48); i++) {
    const s = section(i);
    if (u32(s + 4) !== 2) continue; // SHT_SYMTAB
    const names = u32(section(u32(s + 24)) + 16);
    for (let o = u32(s + 16), end = o + u32(s + 20); o < end; o += 16) {
      const type = v.getUint8(o + 12) & 15, index = u16(o + 14);
      if (type !== 2 && type !== 0) continue; // functions and assembly labels
      if (index === 0 || index >= 0xff00 || !(u32(section(index) + 8) & 4)) continue; // code only
      let end = names + u32(o);
      while (bytes[end]) end++;
      const name = new TextDecoder().decode(bytes.subarray(names + u32(o), end));
      if (name && !/^[.$]|^_(image|stack|bss|heap)/.test(name)) symbols.push({ address: u32(o + 4), name });
    }
  }
  return symbols.sort((a, b) => a.address - b.address);
}

export function symbolAt(symbols, address) {
  let lo = 0, hi = symbols.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (symbols[mid].address <= address) lo = mid + 1;
    else hi = mid;
  }
  const s = symbols[lo - 1];
  return s && { name: s.name, offset: address - s.address };
}

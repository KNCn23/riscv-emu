// Talks to riscv-emu compiled to WebAssembly. No DOM in here, so the tests can
// use it too.

export const STATUS = ["running", "waiting", "off", "reset", "lockup"];
export const TICKS_PER_MS = 10000;

export class Machine {
  constructor(exports, elf) {
    this.wasm = exports;
    this.elf = elf;
    exports._initialize?.();
    this.boot();
  }

  static async load(wasmBytes, elf) {
    const { instance } = await WebAssembly.instantiate(wasmBytes, {});
    return new Machine(instance.exports, elf);
  }

  get memory() { return new Uint8Array(this.wasm.memory.buffer); }

  text(at) {
    const mem = this.memory;
    return new TextDecoder().decode(mem.subarray(at, mem.indexOf(0, at)));
  }

  boot() {
    this.memory.set(this.elf, this.wasm.demo_elf());
    const error = this.wasm.demo_boot(this.elf.length);
    if (error) throw new Error(this.text(error));
  }

  // Each returns a STATUS; a reset is carried out right away.
  advance(ms) { return this.after(this.wasm.demo_advance(Math.round(ms * TICKS_PER_MS))); }
  step() { return this.after(this.wasm.demo_step()); }
  nextTrap() { return this.after(this.wasm.demo_next_trap()); }
  after(status) {
    if (STATUS[status] === "reset") this.boot();
    return STATUS[status];
  }

  type(text) { for (const byte of new TextEncoder().encode(text)) this.wasm.demo_type(byte); }

  output() {
    const { out, outLength } = this.info();
    const text = new TextDecoder("latin1").decode(this.memory.slice(out, out + outLength));
    this.wasm.demo_output_taken();
    return text;
  }

  info() {
    const w = new Uint32Array(this.wasm.memory.buffer, this.wasm.demo_info(), 88);
    const [pc, mstatus, mepc, mcause, mtval, status, current, stepsLow, stepsHigh, traps, ms,
      column, columns, columnTicks, share, faults, ram, out, outLength] = w.subarray(32);
    const tasks = [];
    for (let i = 0, p = 51; i < 8; i++, p += 3) {
      const name = this.guestText(w[p + 1], ram);
      tasks.push({ id: i, state: ["free", "ready", "sleeping", "waiting"][w[p]] ?? "?", name, ticks: w[p + 2] });
    }
    return { x: Array.from(w.subarray(0, 32)), pc, mstatus, mepc, mcause, mtval, status: STATUS[status],
      current, steps: stepsLow + stepsHigh * 2 ** 32, traps, ms, column, columns, columnTicks, share, faults,
      ram, out, outLength, tasks };
  }

  guestText(address, ram) {
    if (address < 0x80000000) return "";
    return this.text(ram + (address - 0x80000000)).slice(0, 16);
  }

  word(address, ram) {
    const offset = address - 0x80000000;
    if (offset < 0 || offset + 4 > 2 << 20) return null;
    return new DataView(this.wasm.memory.buffer).getUint32(ram + offset, true) | 0;
  }

  // Newest last: { share: [ticks of task 0, 1, ...], faults: bit per task }
  history(info, count) {
    const share = new Uint32Array(this.wasm.memory.buffer, info.share, info.columns * 8);
    const faults = new Uint32Array(this.wasm.memory.buffer, info.faults, info.columns);
    const result = [];
    for (let c = info.column - Math.min(count, info.columns) + 1; c <= info.column; c++) {
      if (c < 0) { result.push(null); continue; }
      const i = c % info.columns;
      result.push({ share: share.subarray(i * 8, i * 8 + 8), faults: faults[i] });
    }
    return result;
  }
}

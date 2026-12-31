// Checks what the demo page relies on, without a browser.
import { readFile } from "node:fs/promises";
import assert from "node:assert/strict";
import { codeSymbols, disassemble, symbolAt } from "./disasm.js";
import { Machine } from "./machine.js";

const read = async (name) => new Uint8Array(await readFile(new URL(name, import.meta.url)));
const elf = await read("mini-riscv-os.elf");
const m = await Machine.load(await read("riscv-emu.wasm"), elf);
const names = () => m.info().tasks.filter((t) => t.state !== "free").map((t) => t.name);
const type = (text, ms = 200) => { m.type(text); m.advance(ms); return m.output(); };

// It boots, and the task table is where wasm.c expects it.
m.advance(100);
assert.match(m.output(), /Type 'help' to see commands\.\s+mini> $/);
assert.deepEqual(names(), ["idle", "shell"]);
assert.equal(m.info().ms, 100);
assert.ok(m.info().steps < 100000, "waiting must skip ahead");

// Two busy tasks share the CPU, and the page can see it.
type("spin\rspin\r", 1000);
assert.deepEqual(names(), ["idle", "shell", "spin", "spin"]);
let info = m.info();
const total = [0, 0, 0, 0, 0, 0, 0, 0];
const columns = m.history(info, 51).slice(0, 50); // all but the unfinished one
for (const c of columns) {
  c.share.forEach((t, i) => { total[i] += t; });
  assert.ok(Math.abs(c.share.reduce((a, b) => a + b) - info.columnTicks) < 1000);
}
assert.ok(total[2] > 0.4 * 50 * info.columnTicks && total[3] > 0.4 * 50 * info.columnTicks, String(total));
assert.equal(total[0], 0);
// Columns line up with the timer interrupts: each belongs to one busy task.
assert.ok(columns.slice(5).every((c) => !c.share[2] !== !c.share[3]));
assert.ok(columns.some((c) => c.share[1] > 0), "the shell runs now and then");
assert.ok(info.tasks[2].ticks > 30);

// A crash is reported, marked on its lane, and the rest goes on.
assert.match(type("crash load\r", 500), /load access fault[^]*still here/);
info = m.info();
assert.ok(m.history(info, 60).some((c) => c.faults === 1 << 4));
assert.deepEqual(names(), ["idle", "shell", "spin", "spin"]);
type("kill 2\rkill 3\r");
assert.deepEqual(names(), ["idle", "shell"]);

// Single steps and running to the next trap.
let before = m.info();
m.step();
assert.equal(m.info().steps, before.steps + 1);
before = m.info();
m.nextTrap();
assert.equal(m.info().traps, before.traps + 1);
assert.equal(symbolAt(codeSymbols(elf), m.info().pc).name, "trap_entry");

// Reset and power off.
m.output();
m.type("reboot\r");
m.advance(300);
m.advance(300);
assert.match(m.output(), /\[boot\] UART ready[^]*mini> $/);
m.type("poweroff\r");
assert.equal(m.advance(300), "off");
m.boot();
assert.equal(m.advance(100), "waiting");

// Disassembler: every instruction of the kernel has a name, and known words
// read as the assembler manual writes them.
const known = {
  0x00000013: "nop", 0x00008067: "ret", 0x30200073: "mret", 0x10500073: "wfi", 0x00000073: "ecall",
  0x02a00513: "li a0, 42", 0xff010113: "addi sp, sp, -16", 0x00112623: "sw ra, 12(sp)",
  0xffc52583: "lw a1, -4(a0)", 0x02c5c533: "div a0, a1, a2", 0x40b50533: "sub a0, a0, a1",
  0x4035d513: "srai a0, a1, 3", 0x30047573: "csrrci a0, mstatus, 8", 0x34202573: "csrr a0, mcause",
  0x30529073: "csrw mtvec, t0", 0x00c5a52f: "amoadd.w a0, a2, (a1)", 0xfe000ee3: "beqz zero, 0x7ffffffc",
  0xffdff06f: "j 0x7ffffffc", 0x00000000: ".word 0x00000000",
};
for (const [word, text] of Object.entries(known)) assert.equal(disassemble(word | 0, 0x80000000), text);
const symbols = codeSymbols(elf);
for (const name of ["_start", "trap_entry", "trap_return", "kmain", "shell_run"])
  assert.ok(symbols.some((s) => s.name === name), name);
console.log("web tests: all passed");

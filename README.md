# riscv-emu

**[Try it in your browser](https://kncn23.github.io/riscv-emu/)**: start tasks, crash one, and watch the kernel share the CPU.

A RISC-V computer written from scratch in dependency-free C11, and a small operating system that
boots on it. The emulator runs RV32IMA in machine mode with a timer and a serial port; the kernel
has preemptive tasks and an interactive shell.

It continues [mini-arm-os](https://github.com/KNCn23/mini-arm-os) (UART, timer, shell) and
[mini-rtos](https://github.com/KNCn23/mini-rtos) (tasks, semaphores). Those run on QEMU; this time
the machine underneath is part of the project.

```
mini> spin
Task 2 is spinning. Watch it with 'ps', stop it with 'kill 2'.
mini> crash load

[trap] task 3 (crash): load access fault
       mcause=5 mepc=0x80001e7c mtval=0x00000000
[trap] task killed
The shell is still here.
mini> ps
ID  NAME      STATE     TICKS
0   idle      READY     1
1   shell     RUNNING   0
2   spin      READY     1
```

## The machine

| Address | Device |
|---|---|
| `0x00100000` | power off and reset |
| `0x02000000` | CLINT: `mtime`, `mtimecmp`, software interrupt |
| `0x10000000` | 16550 UART, polled |
| `0x80000000` | RAM, 16 MiB unless `-m` says otherwise |

The addresses are those of QEMU's `virt` board. The hart implements RV32IMA with Zicsr, Zifencei
and Zicntr, all in machine mode: direct and vectored traps, timer and software interrupts, `wfi`.

- **Any guest is safe to run.** An illegal instruction or an access outside RAM becomes a trap in
  the guest. If the guest's trap handler itself cannot run, the emulator reports a lock-up and
  exits.
- **The core knows no operating system.** `cpu.c`, `bus.c` and `elf.c` open no files, read no
  clock and allocate no memory. The host owns the RAM, sets the time and moves the UART's bytes, so
  the same three files run on the command line and in the browser.
- **Runs can be repeated exactly.** With `--icount` time follows the instruction count instead of
  the wall clock.

## The kernel

`os/` holds mini-riscv-os, about 700 lines of C and assembly.

- **Preemption** - the timer interrupts every 10 ms and `trap.S` saves all registers of the running
  task. Returning from the trap into a different task *is* the context switch, so even `spin`, which
  never yields, cannot keep the CPU.
- **Fault isolation of a kind** - a task that traps is reported and killed. Registers are saved in
  the task table and not on the task's stack, so this works with a broken stack pointer too
  (`crash stack`). There is no memory protection: a task can still overwrite another one's data.
- **Semaphores** - the shell waits on one until a crashed task is gone.

Commands: `help` `ps` `spin` `kill` `crash` `uptime` `mem` `echo` `clear` `banner` `reboot`
`poweroff`

## Build and run

Python runs the build. The emulator needs a C11 compiler; the kernel needs one that can target
RISC-V, which [Zig](https://ziglang.org) brings along:

```bash
pip install ziglang==0.17.1
python build.py run
```

Leave with `poweroff`, or `Ctrl-A` then `x`. `build/riscv-emu --help` lists the options.

## Tests

```bash
python build.py test
```

- **[riscv-tests](https://github.com/riscv-software-src/riscv-tests)**, the instruction tests of the
  RISC-V project: 75 of the 77 programs in `rv32ui`, `rv32um`, `rv32ua` and `rv32mi` run, and all 75
  pass. The other two test optional hardware this machine does not have: `pmpaddr` (memory
  protection) and `breakpoint` (debug triggers).
- **Core tests** - illegal encodings, accesses at and beyond both ends of RAM, devices, interrupts
  and damaged ELF files.
- **Fuzzing** - random programs and random ELF files, meant to be run with sanitizers.
- **Kernel tests** - boot, type into the shell, check what comes back.

Passing these tests is not a proof of conformance to the specification.

## Browser demo

`web/` holds the demo page. `web/wasm.c` is a second host for the same core: it keeps time by counting
instructions, 10 million per second, and reads the kernel's task table the way a debugger would to
draw which task had the CPU. The page can also stop the machine, step through single instructions
and run to the next trap.

```bash
python build.py web                      # needs Node for the tests
python -m http.server --directory web    # then open http://localhost:8000
```

## Not there yet

An interrupt controller for the UART, supervisor and user mode, virtual memory. It does not boot
Linux.

## License

MIT. `tests/riscv-tests` is a subset of riscv-tests (commit `7cd98fb`) and riscv-test-env (commit
`6de71ed`), copyright The Regents of the University of California, under the license files in that
folder.

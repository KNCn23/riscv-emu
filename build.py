#!/usr/bin/env python3
"""Builds and tests riscv-emu.

  build.py emu      the emulator
  build.py kernel   mini-riscv-os
  build.py run      both, then boot the kernel
  build.py test     everything, then all tests
  build.py web      the browser demo in web/, then its tests (needs Node)

Environment: CC (default: cc, else zig) and CFLAGS for the emulator, RVCC
(default: zig, from "pip install ziglang") for RISC-V code."""
import concurrent.futures
import os
import pathlib
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent
OUT = ROOT / "build"
EXE = ".exe" if os.name == "nt" else ""
ZIG = [sys.executable, "-m", "ziglang", "cc"]

CC = shlex.split(os.environ.get("CC", "")) or (["cc"] if shutil.which("cc") else ZIG)
CFLAGS = shlex.split(os.environ.get("CFLAGS", "-O2 -g"))
WARN = ["-std=c11", "-Wall", "-Wextra", "-Wpedantic"]
CORE = ["src/cpu.c", "src/bus.c", "src/elf.c"]

RVCC = shlex.split(os.environ.get("RVCC", "")) or [
    *ZIG, "-target", "riscv32-freestanding-none", "-mcpu=generic_rv32+m+a+zicsr+zifencei"]
RVFLAGS = ["-mabi=ilp32", "-mcmodel=medany", "-ffreestanding", "-nostdlib", "-static"]
SUITE = "tests/riscv-tests"
# Tests for optional hardware that this machine does not have.
SKIP = {"breakpoint": "needs debug triggers",
        "pmpaddr": "needs physical memory protection"}


def sh(cmd):
    r = subprocess.run([str(c) for c in cmd], cwd=ROOT)
    if r.returncode:
        sys.exit(r.returncode)


def host(name, sources):
    out = OUT / (name + EXE)
    sh([*CC, *WARN, *CFLAGS, *sources, "-o", out])
    return out


def emulator():
    return host("riscv-emu", [*CORE, "src/term.c", "src/main.c"])


def kernel():
    out = OUT / "mini-riscv-os.elf"
    dirs = ["boot", "kernel", "drivers", "shell"]
    sources = [p for d in dirs for p in sorted((ROOT / "os" / d).glob("*.[cS]"))]
    sh([*RVCC, *RVFLAGS, "-O2", "-std=gnu11", "-Wall", "-Wextra", "-fno-builtin",
        "-fno-sanitize=all", *[f"-Ios/{d}" for d in [*dirs, "include"]],
        "-Wl,-T,os/linker.ld", *sources, "-o", out])
    return out


def isa_tests():
    (OUT / "isa").mkdir(exist_ok=True)

    def compile_one(source):
        out = OUT / "isa" / f"{source.parent.name}-{source.stem}"
        r = subprocess.run([*RVCC, *RVFLAGS, f"-I{SUITE}/env/p",
                            f"-I{SUITE}/isa/macros/scalar",
                            f"-Wl,-T,{SUITE}/env/p/link.ld", str(source), "-o", str(out)],
                           cwd=ROOT)
        return out if r.returncode == 0 else None
    sources = sorted(p for p in (ROOT / SUITE / "isa").glob("rv32*/*.S")
                     if p.stem not in SKIP)
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        built = list(pool.map(compile_one, sources))
    if None in built:
        sys.exit("some riscv-tests did not compile")
    return built


def test():
    sh([host("test_core", [*CORE, "tests/test_core.c"])])
    sh([host("fuzz", [*CORE, "tests/fuzz.c"])])
    sh([host("run_isa", [*CORE, "tests/run_isa.c"]), *isa_tests()])
    for name, why in SKIP.items():
        print(f"  skipped {name}: {why}", flush=True)
    sh([sys.executable, "tests/test_os.py", emulator(), kernel()])


def web():
    exports = ["elf", "boot", "type", "advance", "step", "next_trap", "info", "output_taken"]
    sh([*ZIG, "-target", "wasm32-wasi", "-mexec-model=reactor", *WARN, "-O2", "-Wl,--strip-all",
        *[f"-Wl,--export=demo_{e}" for e in exports], *CORE, "web/wasm.c",
        "-o", "web/riscv-emu.wasm"])
    shutil.copy(kernel(), ROOT / "web")
    sh(["node", "web/test.mjs"])


def main():
    command = sys.argv[1] if len(sys.argv) == 2 else ""
    OUT.mkdir(exist_ok=True)
    if command == "emu":
        emulator()
    elif command == "kernel":
        kernel()
    elif command == "run":
        sh([emulator(), kernel()])
    elif command == "test":
        test()
    elif command == "web":
        web()
    else:
        sys.exit(__doc__)


main()

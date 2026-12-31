"""Boots mini-riscv-os on the emulator and talks to its shell.

Nearly everything runs with --icount, where time follows the instruction
count, so a run does not depend on the speed of the machine.
Usage: test_os.py EMULATOR KERNEL"""
import re
import subprocess
import sys

EMU, KERNEL = sys.argv[1:3]
failures = 0


def boot(commands, *options):
    r = subprocess.run([EMU, "--icount", "--max-steps", "300000000", *options, KERNEL],
                       input="".join(c + "\r" for c in commands).encode(),
                       capture_output=True, timeout=300)
    return r.returncode, r.stdout.decode().replace("\r\n", "\n"), r.stderr.decode()


def check(name, ok, output=""):
    global failures
    if not ok:
        failures += 1
        print(f"FAIL {name}\n{output}")


def section(out, command):
    """What the shell printed for one command."""
    return out.split(f"mini> {command}\n", 1)[-1].split("mini> ", 1)[0]


def tasks(ps):
    return re.findall(r"^(\d) +(\w+) +(\w+) +(\d+)$", ps, re.M)


code, out, err = boot(["help", "echo merhaba  dunya", "nonsense", "mem", "uptime", "poweroff"])
check("boot and power off", code == 0 and out.endswith("Bye.\n") and not err, out + err)
check("help", "List tasks" in section(out, "help"), out)
check("echo", section(out, "echo merhaba  dunya") == "merhaba  dunya\n", out)
check("unknown command",
      section(out, "nonsense") == "unknown command: nonsense (try 'help')\n", out)
check("mem", "/ 1048576 bytes used" in section(out, "mem"), out)
check("uptime", re.fullmatch(r"Uptime: \d+ ms\n", section(out, "uptime")), out)

# The backspaces turn "exho" into "echo".
_, out, _ = boot(["exho\x7f\x7f\x7fcho ok", "poweroff"])
check("line editing", "\nok\n" in out, out)

# Preemption: two tasks that never yield, and the shell still answers.
_, out, _ = boot(["spin", "spin", "echo " + "x" * 60, "ps", "kill 2", "kill 3", "ps",
                  "kill 0", "kill 1", "poweroff"])
_, before, after = (out.split("mini> ps\n") + ["", ""])[:3]
before, after = tasks(before), tasks(after)
check("two spinning tasks both get CPU time",
      [t[1] for t in before] == ["idle", "shell", "spin", "spin"] and
      all(int(t[3]) > 0 for t in before[2:]), out)
check("kill", [t[1] for t in after] == ["idle", "shell"], out)
check("idle and the shell cannot be killed", out.count("it cannot be killed") == 2, out)

# Each fault kills one task and nothing else.
faults = {"illegal": ("illegal instruction", 2, "0x00000000"),
          "load": ("load access fault", 5, "0x00000000"),
          "store": ("store access fault", 7, "0x00000000"),
          "jump": ("instruction access fault", 1, "0x00000000"),
          "stack": ("store access fault", 7, "0xfffffff0")}
_, out, _ = boot([f"crash {k}" for k in faults] + ["ps", "poweroff"])
for kind, (text, cause, mtval) in faults.items():
    s = section(out, f"crash {kind}")
    check(f"crash {kind}", text in s and f"mcause={cause} " in s and f"mtval={mtval}" in s
          and s.endswith("The shell is still here.\n"), s)
check("crashed tasks are gone",
      [t[1] for t in tasks(section(out, "ps"))] == ["idle", "shell"], out)

# A reset also empties the UART's 16-byte FIFO, hence the empty lines.
code, out, _ = boot(["reboot", *[""] * 16, "poweroff"])
check("reboot", code == 0 and out.count("[boot] UART ready") == 2, out)

a, b = [boot(["spin", "ps", "uptime", "mem", "poweroff"], "--stats") for _ in range(2)]
check("runs are reproducible", a[1] == b[1] and " traps" in a[2] and
      a[2].split(" traps")[0] == b[2].split(" traps")[0], a[1] + b[1])

code, _, err = boot(["spin"], "--max-steps", "1000000")
check("instruction limit", code == 124 and "limit" in err, err)
r = subprocess.run([EMU, __file__], capture_output=True, stdin=subprocess.DEVNULL)
check("a file that is not a kernel", r.returncode == 2 and b"not an ELF file" in r.stderr)
r = subprocess.run([EMU, KERNEL], input=b"echo live\rpoweroff\r", capture_output=True,
                   timeout=60)
check("real clock", r.returncode == 0 and b"\nlive\r\n" in r.stdout, r.stdout.decode())

print("os tests:", f"{failures} failed" if failures else "all passed")
sys.exit(failures != 0)

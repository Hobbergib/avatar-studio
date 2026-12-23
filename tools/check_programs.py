#!/usr/bin/env python3
"""Checks that a PS4 would load the program files in a package.

Emulators accept files that a real PS4 may refuse, so this looks at what the
console's loader reads: every block of memory must be listed once, start on a
16 KB page and not run into the next one. The files that pass are laid out like
those of homebrew known to run on real consoles.
"""
import struct
import sys

LOAD, RELRO, PROCESS, MODULE = 1, 0x61000010, 0x61000001, 0x61000002
PAGE = 0x4000
SYSTEM = 0x04508101  # built for system software 4.50, like other homebrew


def check(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x4f\x15\x3d\x1d":
        return ["is not a signed program file"]
    blocks = struct.unpack_from("<H", data, 24)[0]
    elf = 32 + 32 * blocks
    if data[elf:elf + 4] != b"\x7fELF":
        return ["has no program inside"]
    table = elf + struct.unpack_from("<Q", data, elf + 32)[0]
    count = struct.unpack_from("<H", data, elf + 56)[0]
    segments = [struct.unpack_from("<IIQQQQQQ", data, table + 56 * i) for i in range(count)]
    problems, memory = [], []
    for kind, _, _, start, _, in_file, in_memory, align in segments:
        if kind in (LOAD, RELRO):
            memory.append((start, start + in_memory))
            if align != PAGE or start % PAGE:
                problems.append(f"memory at {start:#x} does not start on a page")
            if in_file > in_memory:
                problems.append(f"memory at {start:#x} is smaller than its contents")
    memory.sort()
    if len(memory) < 2:
        problems.append("lists too little memory")
    for (a, a_end), (b, _) in zip(memory, memory[1:]):
        if b < a_end:
            problems.append(f"lists the memory at {b:#x} twice")

    # The system version is in a small block inside one of the stored segments.
    for kind, _, at, _, _, _, _, _ in segments:
        if kind not in (PROCESS, MODULE):
            continue
        for i in range(blocks):
            flags, stored, size, _ = struct.unpack_from("<QQQQ", data, 32 + 32 * i)
            home = segments[(flags >> 20) & 0xFFF]
            if flags & 0x800 and home[2] <= at < home[2] + home[5]:
                version = struct.unpack_from("<I", data, stored + at - home[2] + 16)[0]
                if version != SYSTEM:
                    problems.append(f"says it was built for system {version:#010x}, not {SYSTEM:#010x}")
                break
    return problems


bad = 0
for name in sys.argv[1:]:
    for problem in check(name):
        print(f"{name}: {problem}")
        bad += 1
print(f"programs: {len(sys.argv) - 1} files, {bad} problems")
sys.exit(1 if bad else 0)

"""Compare 100F6890 guest panel headers and 100F7AB6 counter goals.

Synthetic RAM records only. Skip display allocation and supply the original
counter widths and the first side capacity at the second entry point.
"""

import subprocess
import sys, struct, hashlib, pefile
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_ECX,
    UC_X86_REG_FPCW,
    UC_X86_REG_EBX,
    UC_X86_REG_ESP,
    UC_X86_REG_EIP,
)
from verify_original_guest import DIGEST

raw = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(raw).hexdigest() == DIGEST
u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(0x10000000, 0x3000000)
u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
u.mem_map(0, 4096)
u.mem_map(0x21000000, 0x400000)
row, panel, stack = 0x21001000, 0x21005000, 0x2100F000


def put(a, *items):
    u.mem_write(a, struct.pack("<" + "I" * len(items), *items))


def word(a):
    return int.from_bytes(u.mem_read(a, 4), "little")


put(0x10A71058, row - 4)
put(0x10A71074, 0x21010000)
put(0x10A71070, 0x21100000)
put(0x10A71068, 0x21006000)
put(0x21006000 + 292, 3184)
put(0x21010000 + 4 + 148 * 42 + 144, 123)
put(0x21100000 + 0x1BBE48 + 52 * (4 * 42), 210, 212, 10, 11)
put(row + 8, 42, 0, 0)
put(row + 1140, 737)
put(row + 1536, 31, 29)
put(row + 1656, 12, 14)
u.reg_write(UC_X86_REG_FPCW, 0x37F)
cases = [
    (side, rate, color, tint)
    for side in (0, 1)
    for color in (0, 1)
    for rate in (
        0,
        5499,
        5500,
        6499,
        6500,
        7999,
        8000,
        8999,
        9000,
        9499,
        9500,
        9799,
        9800,
        10000,
    )
    for tint in (0, 10, 11, 12, 13, 14, 15, 16, 17)
]
payload = "".join(f"{s} {r} {c} {t} {n}\n" for n, (s, r, c, t) in enumerate(cases))
actual = subprocess.check_output(
    [sys.argv[2], "--score-panels", sys.argv[1]], input=payload, text=True
).splitlines()
assert len(actual) == len(cases)
for n, (side, rate, color, tint) in enumerate(cases):
    put(row + 20, color)
    put(row + 872 + 320 * side, tint)
    score = row + 1460 + 84 * side
    put(score, 210, 7, 900 + n, 0, n % 12, *range(n, n + 5), 0, 80 + n, rate)
    put(score + 68, n % 3)
    u.mem_write(panel, bytes(248))
    put(stack, 0, 0x21007100, side, 0, 0, 38)
    u.reg_write(UC_X86_REG_ESP, stack)
    u.reg_write(UC_X86_REG_ECX, panel)
    u.emu_start(0x100F6890, 0x100F6C69, count=12000)
    assert u.reg_read(UC_X86_REG_EIP) == 0x100F6C69
    sp = u.reg_read(UC_X86_REG_ESP)
    owner, table, count, priority = struct.unpack("<4I", u.mem_read(sp, 16))
    assert owner == panel + 24 and count == 5 and priority == 38
    name = bytes(u.mem_read(word(table + 44), 50)).split(b"\0")[0]
    grade = int(name.split(b"_")[-1])
    expected = [grade, word(panel + 20), color ^ side, word(panel + 240)]
    expected.extend(struct.unpack("<4I", u.mem_read(panel + 224, 16)))
    # Resume at the counter setup after the display allocation calls.
    # Preserve the original metadata, collection delta and record pointers.
    sp += 16
    put(sp + 0x78, 200)
    for j, width in enumerate(
        (4, 4, 4, 4, 4, 4, 2, 2, 4, 4, 3, 1, 3, 1, 4, 1, 4, 4, 4, 4, 4, 4, 4)
    ):
        counter = 0x21300000 + 1024 * j
        put(panel + 112 + 4 * j, counter)
        put(counter + 24, width)
    u.reg_write(UC_X86_REG_ESP, sp)
    u.reg_write(UC_X86_REG_EBX, panel)
    u.emu_start(0x100F7AB6, 0x100F8475, count=12000)
    assert u.reg_read(UC_X86_REG_EIP) == 0x100F8475
    expected.extend(word(0x21300000 + 1024 * j + 772) for j in range(23))
    got = list(map(int, actual[n].split()))
    assert expected == got, (
        n,
        [(i, a, b) for i, (a, b) in enumerate(zip(expected, got)) if a != b],
    )
print(f"PASS {len(cases)} player panel inputs and {23*len(cases)} counter goals")

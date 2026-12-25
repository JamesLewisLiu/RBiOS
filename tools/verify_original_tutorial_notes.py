"""Compare inactive note records with the pinned tutorial constructors."""

import hashlib, struct, sys, subprocess, pefile
from pathlib import Path
from verify_original_guest import DIGEST

b = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(b).hexdigest() != DIGEST:
    raise ValueError("Unexpected module")
p = pefile.PE(data=b, fast_load=True)
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ESP,
    UC_X86_REG_ESI,
    UC_X86_REG_EIP,
    UC_X86_REG_EAX,
    UC_X86_REG_ECX,
)

u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(0, 4096)
u.mem_map(0x10000000, 0x3000000)
u.mem_write(0x10000000, p.get_memory_mapped_image())
D = 0x20000000
u.mem_map(D, 0x200000)
S = D + 0x1FF000


def w(a, v):
    u.mem_write(a, v.to_bytes(4, "little"))


def r(a):
    return int.from_bytes(u.mem_read(a, 4), "little")


sizes = [0x1B4]
w(0x10A71058, D + 0x10000)


def hook(u, a, n, c):
    if a in (0x1002F35D, 0x1001D340):
        sp = u.reg_read(UC_X86_REG_ESP)
        if a == 0x1002F35D:
            u.reg_write(UC_X86_REG_EAX, D + 4096 * len(sizes))
            sizes.append(r(sp + 4))
        u.reg_write(UC_X86_REG_EIP, r(sp))
        u.reg_write(UC_X86_REG_ESP, sp + (4 if a == 0x1002F35D else 8))


u.hook_add(UC_HOOK_CODE, hook)
for a in (0x1015ADA0, 0x1015B7B0):
    w(S, D + 0x180000)
    u.reg_write(UC_X86_REG_ESP, S)
    u.reg_write(UC_X86_REG_ESI, D)
    u.reg_write(UC_X86_REG_ECX, D)
    u.emu_start(a, D + 0x180000, count=5000)
    if u.reg_read(UC_X86_REG_EIP) != D + 0x180000:
        raise RuntimeError("Incomplete constructor")
if sizes != [436, 356, 60] + [120] * 5:
    raise RuntimeError("Unexpected allocation sequence")
rows = subprocess.check_output(
    [sys.argv[2], "--tutorial-notes"], text=True
).splitlines()
if len(rows) != 256 * 8:
    raise RuntimeError("Incomplete pool")
checked = 0
for index, line in enumerate(rows):
    i = index % 8
    expected = struct.unpack(
        "<%dI" % (sizes[i] // 4), u.mem_read(D + 4096 * i, sizes[i])
    )
    actual = list(map(int, line.split()))
    if len(actual) != len(expected):
        raise RuntimeError("Record length mismatch")
    for j, (x, y) in enumerate(zip(expected, actual)):
        if (i == 0 or i >= 3) and j * 4 in (0x48, 0x5C):
            continue
        if D <= x < D + 0x10000:
            if not y:
                raise RuntimeError("Missing linked owner")
            continue
        if x != y:
            raise RuntimeError(f"Record {index} +{j*4:#x}: {x:#x} vs {y:#x}")
        checked += 1
print(f"PASS 256 notes, {checked} non-pointer words")

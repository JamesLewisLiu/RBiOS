"""Compare 1008C840 skill tables and all chart records with synthetic offline inputs."""

import sys, hashlib, struct
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_ESP,
    UC_X86_REG_EIP,
    UC_X86_REG_FPCW,
    UC_X86_REG_EAX,
    UC_X86_REG_EBX,
    UC_X86_REG_ECX,
    UC_X86_REG_EDX,
)
import pefile
from verify_original_guest import DIGEST

raw = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(raw).hexdigest() == DIGEST
u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(0x10000000, 0x3000000)
u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
u.mem_map(0x20000000, 0x600000)
row, phase, records, items, music, chara = (
    0x20002000,
    0x20008000,
    0x20010000,
    0x20100000,
    0x20200000,
    0x20450000,
)
stack, end = 0x205F0000, 0x205F1000


def put(a, *v):
    u.mem_write(a, struct.pack("<" + "I" * len(v), *v))


def word(a):
    return int.from_bytes(u.mem_read(a, 4), "little")


for dest, src in [
    (0x10A71058, row - 4),
    (0x10A71054, phase),
    (0x10A71060, items),
    (0x10A71070, music),
    (0x10A71074, records),
    (0x10A710C0, chara),
]:
    put(dest, src)
for i in range(15):
    put(items + 4 + 4 * i, items + 0x10000 + 0x8000 * i)
put(phase + 20, 27)
u.reg_write(UC_X86_REG_FPCW, 0x37F)
u.mem_map(0, 4096)
import subprocess

actual = subprocess.check_output([sys.argv[2], "--result-skill", sys.argv[1]])
assert len(actual) == 5 * (0x88BAC + 32)
for count in (0, 1, 24, 48, 120):
    u.mem_write(records, bytes(0x88BAC))
    for i in range(945):
        cat = 0x101B4198 + 556 * i
        v = word(cat)
        assert v < 945
        put(music + 0x1EBE18 + 144 * v + 140, (0xFFFFFFFF, 1, 0)[i % 3])
        put(music + 0x1EBE18 + 144 * v + 24, 2, 1, 2, 3, 4)
        put(music + 0x1EBE18 + 144 * v + 44, 210, 310, 410, 510)
        put(music + 0x1EBE18 + 144 * v + 76, 10, 10, 10, 10)
        if i >= count // 2 and not 856 <= i < 856 + (count + 1) // 2:
            continue
        for d in range(4):
            ptr = records + 4 + 148 * (i + 945 * d)
            put(ptr, i, d, 1, 3)
            put(ptr + 24, 300 + i % 11, 100 + i % 15)
            put(ptr + 140, 2)
    put(stack, end, records)
    u.reg_write(UC_X86_REG_ESP, stack)
    u.emu_start(0x1008C840, end, count=2000000)
    assert u.reg_read(UC_X86_REG_EIP) == end and u.reg_read(UC_X86_REG_ESP) == stack + 8
    slots = bytes(u.mem_read(records + 559444, 600))
    rows = list(struct.iter_unpack("<iif", slots))
    a = sum(r[0] != -1 for r in rows[:20])
    b = sum(r[0] != -1 for r in rows[20:])
    assert a <= 20 and b <= 30
    expected = u.mem_read(records, 0x88BAC)
    observed = actual[:0x88BAC]
    assert expected == observed, (
        count,
        [i for i in range(len(expected)) if expected[i] != observed[i]][:10],
    )
    total = 0.0
    for _, _, value in rows:
        total = struct.unpack("<f", struct.pack("<f", total + value))[0]
    assert actual[0x88BAC : 0x88BAC + 4] == struct.pack("<f", total)
    sums, player = 0x20460000, 0x20461000
    put(stack, end)
    u.reg_write(UC_X86_REG_ESP, stack)
    u.reg_write(UC_X86_REG_EBX, sums)
    u.emu_start(0x100AD390, end, count=2000000)
    assert u.reg_read(UC_X86_REG_EIP) == end
    for j in range(5):
        put(player + 228 + 4 * j, 11 + j)
        u.reg_write(UC_X86_REG_ESP, stack)
        u.reg_write(UC_X86_REG_EAX, word(sums + 4 * j))
        u.reg_write(UC_X86_REG_ECX, j)
        u.reg_write(UC_X86_REG_EDX, player)
        u.emu_start(0x10086DE0, end, count=500)
        assert u.reg_read(UC_X86_REG_EIP) == end
    values = [word(player + offset) for offset in (116, 124, 128, 132, 136)]
    values.extend([int(total * 10), max(0, min(10, int(total // 500) - 1))])
    got = struct.unpack_from("<7I", actual, 0x88BAC + 4)
    assert tuple(values) == got, (values, got)
    actual = actual[0x88BAC + 32 :]
    print("PASS", count, "songs, lists", a, b, "skill", total)

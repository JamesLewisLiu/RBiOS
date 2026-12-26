"""Compare 100BA880 against the native mode reward fixture.

Use synthetic volatile records, the pinned image and isolated x86.
The allocator, vector storage, item_ctrl copy, parameter map lookup
and clock are test services. No game process or network is started.
"""

import hashlib
import struct
import subprocess
import sys
from pathlib import Path

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EDI as DI,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_EDX as DX,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def trace(image):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    base = 0x20000000
    u.mem_map(base, 0x800000)
    stack, end = base + 0x7F0000, base + 0x7FF000
    scene, panel, items, announcements, account, config, params = [
        base + 4096 * i for i in range(7)
    ]
    music, records = base + 0x100000, base + 0x400000
    output = panel + 0x104
    heap = base + 0x500000
    grants = []

    def put(a, *values):
        u.mem_write(a, struct.pack("<" + "I" * len(values), *values))

    def read(a):
        return int.from_bytes(u.mem_read(a, 4), "little")

    def byte(a):
        return u.mem_read(a, 1)[0]

    def vector(v, stride, count=0):
        nonlocal heap
        put(v, heap)
        put(heap, v)
        heap += 4
        put(v + 12, heap, heap + count * stride, heap + 64 * stride)
        heap += 64 * stride

    def item(g, i):
        return read(items + 4 + 4 * g) + 24 * i

    def entry(g, i):
        return read(announcements + 4 + 4 * g) + 16 * i

    def notice(g, i, n):
        put(entry(g, i) + 8, n, 1)

    for a, v in [
        (0x10A71060, items),
        (0x10A71064, announcements),
        (0x10A7105C, account),
        (0x10A7106C, config),
        (0x10A71070, music),
        (0x10A71074, records),
        (scene + 0x120, panel),
    ]:
        put(a, v)
    for group in range(15):
        put(items + 4 + 4 * group, base + 0x10000 + group * 0x6000)
        put(announcements + 4 + 4 * group, base + 0x80000 + group * 0x4000)
    pairs = [
        (0, 44),
        (6, 2),
        (6, 3),
        (6, 86),
        (7, 3),
        (13, 44),
        (6, 4),
        (6, 5),
        (14, 1),
    ]
    for g, i in pairs:
        put(item(g, i), g, i)
        put(entry(g, i), g, i)
    put(config + 20, 0x101)
    put(music + 0x1EBE30 + 144 * 44, 2, *([0xFFFFFFFF] * 4))
    for (g, i), value in zip(pairs, (3, 4, 1, 7, 0, 5)):
        notice(g, i, value)
    u.mem_write(item(6, 3) + 21, b"\x01")

    def hook(cpu, a, size, ctx):
        nonlocal heap
        reg = cpu.reg_read
        sp = reg(SP)

        def ret(pop=0):
            cpu.reg_write(IP, read(sp))
            cpu.reg_write(SP, sp + 4 + pop)

        if a == 0x10010630:
            vector(read(sp + 4), 20)
            ret(4)
        elif a == 0x100087B0:
            v = reg(DI)
            pos = read(v + 16)
            if not pos:
                vector(v, 20)
                pos = read(v + 16)
            if pos + 20 > read(v + 20):
                raise ValueError("fixture vector overflow")
            u.mem_write(pos, bytes(u.mem_read(read(sp + 4), 20)))
            put(v + 16, pos + 20)
            ret(4)
        elif a == 0x10008710:
            cpu.reg_write(AX, read(reg(AX) + 12) + 20 * read(sp + 4))
            ret(4)
        elif a == 0x1008B170:
            v = reg(SI)
            vector(v, 16, len(grants))
            for j, row in enumerate(grants):
                put(read(v + 12) + 16 * j, *row)
            cpu.reg_write(AX, v)
            ret()
        elif a == 0x1002F35D:
            cpu.reg_write(AX, heap)
            heap += read(sp + 4)
            ret()
        elif a == 0x1002F337:
            ret()
        elif a == 0x10084D10:
            cpu.reg_write(AX, params)
            ret()
        elif a == 0x10085ED2:
            cpu.reg_write(AX, 67000)
            cpu.reg_write(DX, 0)
            cpu.reg_write(IP, a + size)
        elif a == 0x1003F7E0:
            cpu.reg_write(AX, 67)
            cpu.reg_write(DX, 0)
            ret(16)

    for a in (
        0x10010630,
        0x100087B0,
        0x10008710,
        0x1008B170,
        0x1002F35D,
        0x1002F337,
        0x10084D10,
        0x10085ED2,
        0x1003F7E0,
    ):
        u.hook_add(UC_HOOK_CODE, hook, begin=a, end=a)

    for step, plays in enumerate((4, 5, 10, 10, 10)):
        if step == 1:
            notice(13, 44, 2)
            notice(6, 2, 2)
        if step == 2:
            grants = [
                (0, 44, 8, 1),
                (6, 4, 7, 1),
                (6, 5, 7, 257),
                (6, 5, 1, 257),
                (4, 1, 0, 1),
                (13, 44, 8, 1),
                (14, 1, 2, 1),
            ]
        put(account + 24, int(step >= 3))
        put(account + 32, plays)
        vector(output, 20)
        put(stack, end, scene)
        u.reg_write(SP, stack)
        u.emu_start(0x100BA880, end, count=250000)
        if u.reg_read(IP) != end:
            raise RuntimeError("Incomplete collection")
        count = (read(output + 16) - read(output + 12)) // 20
        results = [count]
        for j in range(count):
            row = read(output + 12) + 20 * j
            results.extend([read(row + k) for k in (0, 4, 8, 12)] + [byte(row + 16)])
        for g, i in pairs:
            dst, src = item(g, i), entry(g, i)
            results.extend(
                [
                    read(dst + 8),
                    read(dst + 12),
                    read(dst + 16),
                    byte(dst + 20),
                    byte(src + 12),
                    byte(src + 13),
                ]
            )
        results.extend(read(records + 0x90 + 148 * (44 + 945 * j)) for j in range(4))
        results.extend((read(config + 16), read(config + 72), read(params + 0xA4)))
        yield results


if __name__ == "__main__":
    raw = Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected module")
    native = subprocess.check_output(
        [sys.argv[2], "--mode-unlocks"], text=True
    ).splitlines()
    original = list(
        trace(pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    )
    if len(native) != len(original):
        raise ValueError("Wrong snapshot count")
    for j, (line, expected) in enumerate(zip(native, original)):
        values = list(map(int, line.split()))
        if values != expected:
            raise ValueError(
                (
                    j,
                    len(values),
                    len(expected),
                    [
                        (i, a, b)
                        for i, (a, b) in enumerate(zip(values, expected))
                        if a != b
                    ][:12],
                )
            )
    print("PASS", len(original), "mode batches,", sum(map(len, original)), "fields")

"""Compare mounted stage paths, player metadata and timing with the supplied PE.

Use isolated synthetic owners and call the original leaf functions. Only
the bounded string services are replaced. No game file is written.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_EBX as BX, UC_X86_REG_ECX as CX, UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def verify(root, native):
    module = root / "modules/reflecbeat.dll"
    raw = module.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x300000)
    row, player, music = 0x20001000, 0x20005000, 0x20010000
    stack, end = 0x202fe000, 0x202ff000

    def put(ptr, value):
        u.mem_write(ptr, struct.pack("<I", value & 0xffffffff))

    def words(ptr, count):
        return struct.unpack(f"<{count}i", u.mem_read(ptr, 4 * count))

    def string(ptr):
        return bytes(u.mem_read(ptr, 256)).split(b"\0")[0]

    def copy(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        ret, dst, capacity, src, a, b = words(sp, 6)
        if pc == 0x1002f823:
            text = string(src) % (string(a), b & 255)
        else:
            text = (string(dst) if pc == 0x10030198 else b"") + string(src)
        assert len(text) < capacity
        cpu.mem_write(dst, text + b"\0")
        cpu.reg_write(SP, sp + 4)
        cpu.reg_write(IP, ret)
        cpu.reg_write(AX, 0)

    for pc in (0x100307fe, 0x10030198, 0x1002f823):
        u.hook_add(UC_HOOK_CODE, copy, begin=pc, end=pc)

    def call(pc, eax=0, arg=None):
        put(stack, end)
        if arg is not None:
            put(stack + 4, arg)
        u.reg_write(SP, stack)
        u.reg_write(AX, eax)
        u.reg_write(SI, row)
        u.reg_write(BX, player)
        u.emu_start(pc, end, count=1800)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + (8 if pc == 0x10164630 else 4)
        return u.reg_read(AX)

    # 1015EA80 dispatches 1015EA10 via the original stage vtable.
    # Use the original constant-true method for a completed combo layer.
    game, sheet, panel, combo, methods = [0x20006000 + i * 0x100 for i in range(5)]
    put(game, 0x1028d9c4)
    put(game + 60, sheet)
    put(sheet + 64, 272)
    put(sheet + 80, 5856)
    put(game + 88, panel)
    put(panel + 108, combo)
    put(combo, methods)
    put(methods + 100, 0x1015e710)
    put(0x1247930c, 5856)
    for phase, tick, processed, flags, pending in (
        (2, 5855, 272, 0, -1), (2, 5856, 271, 0, -1), (2, 5856, 272, 0, 4),
        (2, 6516, 271, 0, 4), (2, 50, 0, 256, 3), (2, 5856, 272, 256, 3),
        (3, 5856, 272, 256, -1), (3, 5856, 272, 257, 4),
    ):
        put(game + 12, phase)
        put(game + 16, -1)
        put(game + 108, processed)
        put(game + 176, flags)
        put(0x12479308, tick)
        u.reg_write(CX, game)
        call(0x1015ea80)
        assert words(game + 16, 1) == (pending,)
    print("PASS 8 original stage exit decisions including retirement and timeout")
    put(0x10a71058, row - 4)
    put(0x10a71070, music)
    call(0x100a4c90)
    charts = {}
    for song in range(945):
        put(row + 8, song)
        for diff in range(4):
            put(row + 12, diff)
            chart = string(call(0x1007fc00))
            if not (root / chart.decode("ascii").lstrip("/")).is_file():
                continue
            bank = string(call(0x1007fb80, row))
            assert (root / bank.decode("ascii").lstrip("/")).is_file()
            charts[song, diff] = (chart, bank)
    assert len(charts) == len({pair[0] for pair in charts.values()}) == 2309
    cases = [(song, diff, side) for song, diff in charts for side in (0, 1)]
    inputs = "".join(f"{s} {d} {i}\n" for s, d, i in cases).encode("ascii")
    lines = subprocess.check_output([native, "--stage-inputs", module], input=inputs).splitlines()
    assert len(lines) == len(cases)
    for serial, ((song, diff, side), line) in enumerate(zip(cases, lines)):
        address = 0x101b4198 + 556 * song
        index, = words(address, 1)
        for off, value in ((8, song), (12, diff), (16, diff), (20, side), (1652, serial % 91)):
            put(row + off, value)
        for j, offset in enumerate((44, 76, 60)):
            value = 100 + serial % 93 + 20 * j
            override = (value, 0, -1)[(serial + j) % 3]
            put(music + 0x1ebe18 + 144 * index + offset + 4 * diff, override)
            for i in range(2):
                put(music + 0x1bbe48 + 52 * (4 * index + diff) + 8 * j + 4 * i, value + 10 + i)
        chart, bank, *values = line.split()
        assert (chart, bank) == charts[song, diff], (song, diff)
        call(0x100a4a60, arg=serial % 21)
        expected = words(address + 464, 1) + words(0x12477e48, 3)
        for i in range(2):
            u.mem_write(player, bytes(132))
            call(0x10164630, arg=i)
            expected += words(player + 68, 7)
        call(0x1016aca0, (serial // 2 + side) % 3, (serial // 3) % 2)
        expected += words(0x10a70f30, 8) + words(0x10a70f10, 8)
        expected += (u.mem_read(0x12477d4d, 1)[0],)
        actual = tuple(map(int, values))
        assert actual == expected, ((song, diff, side), actual, expected)
    print(f"PASS {len(charts)} mounted chart and bank paths, {2*len(cases)} players, "
          f"{len(cases)} timing and field configurations")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("native", type=Path)
    args = parser.parse_args()
    verify(args.root, args.native)

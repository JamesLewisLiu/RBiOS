"""Compare original scene 25 dispatch, motion, inertia and view reuse.

The test controls the display countdown, card_all timeline, and external
view methods. No files are mounted by the original code. The native
mounted test independently checks the timeline and the rendered layers.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP, UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def trace(image, case):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    scene = 0x20000000
    u.mem_map(scene, 0x200000)
    render, menu, table, catalog, scroll, music, account, stage, layer, vtable, views = (
        scene+i*4096 for i in (1, 2, 3, 4, 5, 6, 7, 8, 12, 13, 16)
    )
    folder, stack, end = scene+0x40000, scene+0x1E0000, scene+0x1F0000

    def put(p, value):
        u.mem_write(p, struct.pack("<I", value & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def signed(p):
        return struct.unpack("<i", u.mem_read(p, 4))[0]

    for address, value in (
        (0x10A57DD8, render), (0x10A57F58, menu), (menu+96, menu+256), (menu+284, end+4),
        (0x10A71058, stage), (0x10A7105C, account), (stage+10684, int(case == 1)),
        (scene+72, table), (table, 1), (scene+76, 8), (scene+80, scene), (scene+88, 0x100E71B0),
        (scene+129, 1), (scene+184, catalog), (scene+216, scroll), (scene+224, music),
        (music+4, -1), (catalog+4, folder), (folder, 0x1028F640), (0x1247C590, 0),
        (0x1247C5E4, 3), (0x10A71F9C, 0), (folder+629720, 3), (folder+629716, 5),
        (folder+629724, 768), (folder+629728, 328), (folder+629732, 154),
        (folder+629736, -4), (folder+629740, 774), (folder+629748, 0x3F800000),
        (folder+629768, 0x3F800000), (folder+629756, table+4), (table+4, layer),
        (folder+629760, 1), (layer, 0x1018A294), (folder+8, 0x101),
        (folder+4, 2 if case == 13 else 0), (folder+20, 42), (folder+24, 1),
        (folder+28, 0 if case == 13 else 18), (folder+7684, 0 if case == 13 else 6),
        (0x1036C990, 0), (0x1036C994, views), (0x1036C998, 0),
    ):
        put(address, value)
    for index in range(60):
        view = views+204*index
        put(view, vtable)
        put(view+200, view+204 if index < 59 else 0)
    if case != 13:
        for i in range(18):
            record = folder+9072+124*i
            put(folder+492912+4*i, record)
            put(record+20, 0x101B4198+556*(i or 42))
            put(record+24, int(i == 0))
            put(record+32, i)
            put(record+36, 1)
    u.reg_write(CW, 0x37F)
    calls = []
    # The view methods receive a real record and the original computed position.
    pops = {12: 0, 16: 0, 24: 4, 28: 4, 36: 8, 52: 4, 60: 0, 64: 8, 68: 4, 72: 4, 80: 0, 96: 4}
    for offset in pops:
        put(vtable+offset, end+256+offset)

    def hook(cpu, pc, size, unused):
        sp = cpu.reg_read(SP)
        ret, a, b, c, d = (word(sp+4*i) for i in range(5))
        result = pop = 0
        if pc == 0x10033A90:
            if c > 0xB220:
                raise ValueError("Unexpected folder fill")
            cpu.mem_write(a, bytes([b])*c)
            result = a
        elif pc == 0x1002FAFA:
            if b != 3800 or d != b:
                raise ValueError("Unexpected column map size")
            cpu.mem_write(a, bytes(cpu.mem_read(c, d)))
        elif pc in (end+4, 0x100297B0, 0x10029CB0, 0x1002B0D0):
            pop = 4
        elif pc == 0x1002B6A0:
            result = 1
        elif pc == 0x100297F0:
            if bytes(cpu.mem_read(a, 7)) != b"change\0":
                raise ValueError("Unexpected folder label")
            pop = 12
        elif pc == 0x10029920:
            key = bytes(cpu.mem_read(a, 7)).decode()
            result = layer+128+32*int(key[-2:])
            pop = 4
        elif pc == 0x10029900:
            result = (8, 9, 10, 11, 1)[tick]
        elif pc == 0x100299F0:
            result, pop = 8, 4
        elif pc >= end+256:
            offset = pc-end-256
            pop = pops[offset]
            view = cpu.reg_read(CX)
            if offset == 96:
                put(view+48, word(a+20))
                put(view+52, word(a+24))
            elif offset == 64:
                put(view+92, a)
            elif offset == 36:
                calls.extend([(view-views)//204, word(word(view+48)), word(view+52),
                              signed(sp+4), signed(sp+8), word(view+92)])
        else:
            raise ValueError(hex(pc))
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp+4+pop)
        cpu.reg_write(IP, ret)

    hooks = [end+4, 0x10033A90, 0x1002FAFA, 0x100297B0, 0x10029CB0, 0x1002B0D0,
             0x1002B6A0, 0x100297F0, 0x10029920, 0x10029900, 0x100299F0]
    for pc in hooks+[end+256+i for i in pops]:
        u.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    rows = []
    for tick in range(41):
        calls.clear()
        for pc in (0x1000DEC0, 0x10125A30, 0x10124FE0):
            put(stack, end)
            u.reg_write(SP, stack)
            u.reg_write(SI, scene+80)
            u.reg_write(CX, folder)
            u.reg_write(AX, folder)
            try:
                u.emu_start(pc, end, count=100000)
            except Exception as exc:
                raise ValueError(f"Entry fault at {u.reg_read(IP):08x} on tick {tick}") from exc
            if u.reg_read(IP) != end or u.reg_read(SP) != stack+4:
                raise ValueError(f"Entry stopped at {u.reg_read(IP):08x}")
        row = [case, tick, word(scene+120), word(scene+124), word(scene+128)&255,
               word(scene+132), word(scene+136), word(render+748), word(scene+112),
               word(folder+56), word(folder+60), word(folder+76)&255,
               word(folder+40), word(folder+52), word(0x1036C998)]
        rows.append(" ".join(map(str, row+calls)))
        if word(render+748):
            put(render+748, word(render+748)-1)
        if case == 1 and tick in (2, 13, 29):
            u.mem_write(folder+48, struct.pack("<f", -160 if tick == 2 else 90))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("processes", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    expected = [row for case in (0, 1, 13) for row in trace(image, case)]
    actual = subprocess.check_output([str(args.processes.resolve()), "--music-entry"], text=True).splitlines()
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    for i, (a, b) in enumerate(zip(expected, actual)):
        if a != b:
            raise ValueError(f"Frame {i} original {a} native {b}")
    print("PASS", len(actual), "music entry frames, including motion, inertia, grid wrap and view reuse")


if __name__ == "__main__":
    main()

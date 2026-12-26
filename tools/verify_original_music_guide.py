"""Compare the original genre guide and folder command 3 to native dispatch.

Six released-button routes and a menu timeout share the same clock. The
reference starts after the entry animation. The guide runs in the original
module with movie completion and the button event supplied by the fixture.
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
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    scene = 0x20000000
    cpu.mem_map(scene, 0x200000)
    menu, cabinet, genre, buttons, movie, methods, catalog, folder, stack, end = (
        scene+i*4096 for i in (1, 2, 3, 4, 5, 6, 7, 64, 450, 470)
    )

    def put(p, value):
        cpu.mem_write(p, struct.pack("<I", value & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    timeout = case == 6
    for address, value in (
        (0x10A57F58, menu), (0x10A71078, cabinet), (0x10A71F9C, 0),
        (0x1036C990, 0), (0x1036C99C, 0), (menu+96, methods), (methods+28, end+4),
        (scene+80, scene), (scene+88, 0x100E6FA0), (scene+129, 1), (scene+184, catalog),
        (scene+228, genre), (scene+416, 42), (scene+420, 1), (catalog+4, folder),
        (genre, 0x1028F66C), (genre+20, movie), (genre+24, 1), (movie, movie+16),
        (methods+80, end+8), (methods+20, end+12), (folder, 0x1028F640),
        (folder+8, 0x101), (folder+4, 2 if timeout else 0), (folder+20, 42), (folder+24, 1),
        (folder+28, 0 if timeout else 18), (folder+56, 10), (folder+60, 5),
        (folder+7684, 0 if timeout else 6), (folder+7688, 0 if timeout else 6),
        (folder+629716, 5), (folder+629720, 3), (folder+629724, 768),
        (folder+629728, 328), (folder+629732, 154), (folder+629736, -4),
        (folder+629740, 774), (folder+629748, 0x3F800000), (folder+629768, 0x3F800000),
    ):
        put(address, value)
    cpu.mem_write(menu+101, b"\x01")
    put(menu+120, 1200)
    cpu.reg_write(CW, 0x37F)
    for i in range(6):
        put(genre+52+4*i, buttons+128*i)
        put(buttons+128*i, methods)
        if timeout:
            continue
        for j, value in enumerate((word(0x10279464+4*i), i*3, i*3+3, i*328)):
            put(folder+7692+16*i+4*j, value)
        for j in range(3):
            index = i*3+j
            record = folder+9072+124*index
            put(folder+477792+index*4, record)
            put(folder+492912+index*4, record)
            put(record+20, 0x101B4198+556*(index or 42))
            put(record+24, 1)
            put(record+32, index)

    exit_tick = None
    disabled = set()

    def hook(u, pc, size, unused):
        nonlocal exit_tick
        sp = u.reg_read(SP)
        ret, arg = word(sp), word(sp+4)
        pop = result = 0
        if pc == end+4:
            pop = 4
        elif pc == end+8:
            result = int(not timeout and tick == 21 and u.reg_read(CX) == buttons+128*case)
        elif pc == end+12:
            disabled.add(u.reg_read(CX))
            pop = 4
        elif pc == 0x10029800:
            pop = 8
        elif pc == 0x100297B0:
            pop = 4
        elif pc == 0x100297F0:
            if bytes(u.mem_read(arg, 4)) != b"out\0":
                raise ValueError("Unexpected guide label")
            exit_tick = tick
            pop = 12
        elif pc == 0x100298F0:
            result = int(exit_tick is not None and tick >= exit_tick+30)
        elif pc == 0x100E68D0:
            # Bind the selected song and chart without the graphics owners.
            if arg != (case*3 or 42) or word(sp+8) != 1:
                raise ValueError("Unexpected target chart")
            put(scene+416, arg)
            put(folder+20, arg)
            pop = 8
            result = 1
        else:
            raise ValueError(hex(pc))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    for pc in (end+4, end+8, end+12, 0x10029800, 0x100297B0, 0x100297F0, 0x100298F0, 0x100E68D0):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    rows = []
    for tick in range(100):
        if timeout and tick == 6:
            put(menu+120, 0)
        for pc in (0x1000DEC0, 0x10125A30):
            put(stack, end)
            cpu.reg_write(SP, stack)
            cpu.reg_write(SI, scene+80)
            cpu.reg_write(CX, folder)
            try:
                cpu.emu_start(pc, end, count=20000)
            except Exception as exc:
                raise ValueError(f"Guide fault at {cpu.reg_read(IP):08x}, tick {tick}") from exc
            if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+4:
                raise ValueError(f"Guide stopped at {cpu.reg_read(IP):08x}")
        row = [case, word(scene+132), word(scene+120), word(scene+124), word(scene+128)&255,
               word(scene+136), word(scene+112), word(scene+416), word(folder+56), word(folder+60),
               word(folder+76)&255, word(folder+40), word(folder+68)]
        rows.append(row)
        if word(scene+112):
            if word(scene+112) != 0x100E29A0 or word(menu+120) != 4200 or len(disabled) != 6:
                raise ValueError("Invalid genre handoff")
            return rows
    raise ValueError("Genre controller did not hand off")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("processes", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    expected = [row for case in range(7) for row in trace(image, case)]
    native = subprocess.check_output([str(args.processes.resolve()), "--music-guide"], text=True)
    actual = [list(map(int, line.split())) for line in native.splitlines()]
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    for i, (a, b) in enumerate(zip(expected, actual)):
        if a != b:
            raise ValueError(f"Frame {i}: original {a} native {b}")
    print("PASS", len(expected), "genre controller frames including six choices and timeout")


if __name__ == "__main__":
    main()

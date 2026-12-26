"""Compare 100B66E0's two VS method clocks with the mounted native run.

The PE runs in isolated memory with no external communications. Original
controls receive the same button edges as the native test. The test supplies
the display countdown, sound boundary and visual-only method returns.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EIP as IP,
    UC_X86_REG_ESI as SI, UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def trace(image, flow):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    base = 0x20000000
    u.mem_map(base, 0x500000)
    scene, render, menu, config, account, table, controls, methods, stamps, net, stages, music = (
        base+4096*i for i in (0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 20, 32)
    )
    end, stack = base+0x300000, base+0x400000
    local = flow == 7
    song = 662 if local else 700

    def put(p, value):
        u.mem_write(p, struct.pack("<I", value & 0xffffffff))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    for p, value in (
        (0x10A57DD8, render), (0x10A57F58, menu), (0x10A7106C, config),
        (0x10A7105C, account), (0x10A71058, stages), (0x10A71070, music),
        (0x12477E84, net), (0x10A71F9C, 0), (net+13364, -1),
        (scene, 0x10292324), (scene+72, scene), (scene+80, 0x100B7280),
        (scene+121, 1), (scene+144, scene), (scene+152, 0x100B7950), (scene+193, 1),
        (scene+248, table), (scene+252, 16), (scene+276, table+128), (scene+368, stamps),
        (scene+380, int(local)), (scene+384, int(local)), (scene+388, 2*int(local)),
        (scene+392, -1), (scene+396, song), (scene+400, 0), (scene+404, 3), (scene+408, 3),
        (scene+417, 0x01010101), (stages+4, int(local)), (stages+12, song),
        (stages+292, -1), (music+0x1EBE18+144*song+44, 17),
        (config+196, int(local)), (config+204, int(local)), (config+200, 2*int(local)),
        (render+748, 40), (render+752, 40), (render+756, 5),
        (methods+80, end+4), (methods+20, end+8), (methods+52, end+8),
    ):
        put(p, value)
    for i in range(8):
        put(scene+280+4*i, controls+128*i)
        put(controls+128*i, methods)
    u.reg_write(CW, 0x37F)
    pressed = {47: 1, 51: 3, 55: 7}
    if not local:
        pressed[68] = 0
    exited = False
    memories = []

    def hook(cpu, pc, size, _):
        nonlocal exited
        sp = cpu.reg_read(SP)
        ret, arg = word(sp), word(sp+4)
        pop = result = 0
        if pc == end+4:
            result = int(pressed.get(tick, -1) == (cpu.reg_read(CX)-controls)//128)
        elif pc in (end+8, 0x100B6880, 0x100B6750):
            pop = 4
        elif pc == 0x10068190:
            if arg:
                raise ValueError("Unexpected return argument")
            exited = True
            pop = 4
            result = 1
        elif pc == 0x10065110:
            result = 41
        elif pc == 0x1002F218:
            if arg != 68:
                raise ValueError(f"Unexpected note allocation {arg}")
            result = base+0x280000+len(memories)*256
            memories.append(result)
        elif pc == 0x10033A90:
            n = word(sp+12)
            if n > 4096:
                raise ValueError("Invalid clear length")
            cpu.mem_write(arg, bytes([word(sp+8)&255])*n)
            result = arg
        elif pc not in (0x1002F427, 0x1006BC80, 0x10061610, 0x100B65E0, 0x100B6570, 0x1006B150):
            raise ValueError(hex(pc))
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp+4+pop)
        cpu.reg_write(IP, ret)

    for pc in (end+4, end+8, 0x10068190, 0x10065110, 0x1002F218, 0x10033A90,
               0x1002F427, 0x1006BC80, 0x10061610, 0x100B65E0, 0x100B6570, 0x100B6880,
               0x100B6750, 0x1006B150):
        u.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    rows = []
    for tick in range(900):
        for offset in (72, 144):
            put(stack, end)
            u.reg_write(SP, stack)
            u.reg_write(SI, scene+offset)
            try:
                u.emu_start(0x1000DEC0, end, count=20000)
            except Exception as exc:
                raise ValueError(f"VS fault at {u.reg_read(IP):08x} on frame {tick}") from exc
            if u.reg_read(IP) != end or u.reg_read(SP) != stack+4:
                raise ValueError(f"Unexpected VS return at {u.reg_read(IP):08x}")
        row = [flow, tick]
        row.extend(word(scene+i) for i in (80, 104, 112, 116, 124, 128, 152, 176, 184,
                                           188, 196, 200, 204, 380, 384, 388, 392, 404, 408))
        row.extend([word(scene+120)&255, word(scene+192)&255])
        row.extend(word(render+i) for i in (744, 748, 752, 756))
        rows.append(row)
        if exited:
            break
        if word(render+748):
            put(render+748, word(render+748)-word(render+744))
            put(render+756, word(render+756)+1)
        if word(menu+101)&255 and word(menu+120):
            put(menu+120, word(menu+120)-1)
    if not exited or len(memories) != 2:
        raise ValueError("VS did not initialize both note owners and exit")
    for index, p in enumerate(memories):
        if u.mem_read(p, 68) != b"\xff\x7f\x00\x06"*17:
            raise ValueError("Initial chart cells changed")
        if word(stages+4+56+76*index+64) != p:
            raise ValueError("Missing chart buffer link")
    if [word(config+i) for i in (196, 200, 204)] != [1+int(local), 2, int(not local)]:
        raise ValueError("Unexpected VS exit options")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("resident", type=Path)
    args = parser.parse_args()
    raw = (args.root/"modules"/"reflecbeat.dll").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    expected = [row for flow in (8, 7) for row in trace(image, flow)]
    output = subprocess.check_output([str(args.resident.resolve()), "--versus", str(args.root)], text=True)
    actual = [list(map(int, row.split()[1:])) for row in output.splitlines() if row.startswith("vs ")]
    for index, (a, b) in enumerate(zip(expected, actual)):
        if a != b:
            raise ValueError(f"VS frame {index}: original {a} native {b}")
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    print("PASS", len(actual), "VS frames across skip and expiry, dual clocks, controls and transition")


if __name__ == "__main__":
    main()

"""Trace 100B4270, 100B41C0 and 100B4010 in isolated memory.

Touch edges and elapsed input states are scripted. Movie, attachment and
mail calls are intercepted. No file, device or service is accessed by x86.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def compare(image, route, trace):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    scene = 0x20000000
    cpu.mem_map(scene, 0x20000)
    render, menu, control, config = (
        scene + 0x1000,
        scene + 0x2000,
        scene + 0x3000,
        scene + 0x4000,
    )
    item, table, stack, end = (
        scene + 0x5000,
        scene + 0x6000,
        scene + 0x10000,
        scene + 0x11000,
    )

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def byte(p):
        return cpu.mem_read(p, 1)[0]

    for a, p in [
        (0x10A57DD8, render),
        (0x10A57F58, menu),
        (0x1247901C, control),
        (0x10A71078, config + 0x100),
        (0x10A7106C, config),
        (0x10A71060, item),
    ]:
        put(a, p)
    put(0x10A71F9C, 0)
    put(item + 0x1C, item + 0x100)
    put(control + 0xD4, control + 0x100)
    put(control + 0x108, 55)
    put(config + 8, 99)
    put(menu + 0x1D4, 1)
    put(menu + 0x78, 900)
    put(scene, 0x10292424)
    put(scene + 0x48, scene)
    put(scene + 0x50, 0x100B4270)
    put(scene + 0x79, 1)
    put(scene + 0xB0, table)
    put(scene + 0xB4, 4)
    put(scene + 0xBC, table + 0x40)
    put(table, table + 0x100)
    buttons = [scene + 0x7000 + i * 0x200 for i in range(4)]
    for i, p in enumerate(buttons):
        put(scene + 0xC0 + i * 4, p)
        put(p, 0x10294414 if not i else 0x10294354)
        put(p + 40, 7)
    events = []

    def hook(cpu, address, size, _):
        cleanup = {0x100297F0: 12, 0x100740A0: 0, 0x10068190: 4}
        if address not in cleanup:
            return
        sp = cpu.reg_read(SP)
        if (
            address == 0x100297F0
            and bytes(cpu.mem_read(word(sp + 4), 17)) != b"characard_select\0"
        ):
            raise ValueError("Opening cue mismatch")
        if address == 0x10068190 and word(sp + 4):
            raise ValueError("Unexpected parent argument")
        events.append(address)
        cpu.reg_write(AX, 1)
        cpu.reg_write(SP, sp + 4 + cleanup[address])
        cpu.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, hook)
    for tick, native in enumerate(trace):
        put(control + 0x104, int(tick == 42))
        put(control + 0x124, int(tick == 42))
        put(control + 0x13C, int(route == 124))
        if route == 124 and tick == 345:
            put(menu + 0x78, 0)
        put(buttons[2] + 40, 5 if route == 24 and tick == 46 else 7)
        put(buttons[0] + 40, 5 if route == 24 and tick == 48 else 7)
        cpu.reg_write(SP, stack)
        put(stack, end)
        cpu.reg_write(SI, scene + 0x48)
        cpu.emu_start(0x1000DEC0, end, count=2000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Opening callback did not return")
        if word(render + 748):
            put(render + 748, word(render + 748) - word(render + 744))
        expected = (
            [word(scene + i) for i in (0x50, 0x68, 0x70, 0x74)]
            + [byte(scene + 0x78)]
            + [word(scene + i) for i in (0x7C, 0x80, 0xD4)]
            + [word(render + 748), word(config + 8)]
        )
        if expected != native:
            raise ValueError(
                f"Route {route} tick {tick}: original {expected}, native {native}"
            )
    expected = [0x100297F0] + ([0x100740A0] if route == 24 else []) + [0x10068190]
    if events != expected:
        raise ValueError(f"Unexpected events {events}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    output = subprocess.check_output(
        [str(args.executable.resolve()), "--opening"], text=True
    )
    cases = {}
    for line in output.splitlines():
        inputs, state = line.split("|")
        route, tick = map(int, inputs.split())
        frames = cases.setdefault(route, [])
        if tick != len(frames):
            raise ValueError("Missing tick")
        frames.append(list(map(int, state.split())))
    if {k: len(v) for k, v in cases.items()} != {24: 50, 124: 347}:
        raise ValueError("Incomplete opening cases")
    for route, frames in cases.items():
        compare(image, route, frames)
    print("PASS 397 opening ticks across character selection and claimed-touch timeout")


if __name__ == "__main__":
    main()

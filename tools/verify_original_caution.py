"""Compare 100BE520 and the transition counters in 10077C20 in isolated memory.

The display, movie, and mailbox calls are intercepted. No game services or
bookkeeping operations are invoked by this fixture.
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
    UC_X86_REG_EBX as BX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def compare(image, native):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    scene = 0x20000000
    cpu.mem_map(scene, 0x20000)
    state, render, table = scene + 0x1000, scene + 0x2000, scene + 0x3000
    stack, end = scene + 0x10000, scene + 0x11000

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def byte(p):
        return cpu.mem_read(p, 1)[0]

    put(0x10A57F58, 0)
    put(0x10A57DD8, render)
    put(scene, 0x102920A4)
    put(scene + 0x48, state)
    put(scene + 0x4C, table)
    put(scene + 0x50, 1)
    put(table, table + 0x100)
    put(state, scene)
    put(state + 8, 0x100BE520)
    put(state + 0x31, 1)
    put(render + 741, 1)
    events = []

    def hook(cpu, address, size, _):
        sp = cpu.reg_read(SP)
        if address == 0x10077C28:
            cpu.reg_write(BX, 0)
            # Skip D3D unbinding but execute the capture flag update.
            cpu.reg_write(IP, 0x10077C4E)
        elif address == 0x10077C82:
            cpu.reg_write(IP, 0x10077DB0)
        elif address == 0x10077DE0:
            cpu.reg_write(IP, 0x10077DFE)
        elif address in (0x10077AD0, 0x100297B0, 0x100297E0, 0x10068190):
            cleanup = {0x10077AD0: 0, 0x100297B0: 4, 0x100297E0: 12, 0x10068190: 4}[
                address
            ]
            events.append((tick, address, word(sp + 4) if cleanup else 0))
            cpu.reg_write(SP, sp + 4 + cleanup)
            cpu.reg_write(AX, 1)
            cpu.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, hook)
    if len(native) != 164:
        raise ValueError("Unexpected frame count")
    for tick, row in enumerate(native):
        put(stack, end)
        cpu.reg_write(SP, stack)
        cpu.reg_write(SI, state)
        cpu.emu_start(0x1000DEC0, end, count=1000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Scene callback did not return")
        put(render + 0x214, 0)
        cpu.reg_write(SP, stack)
        cpu.emu_start(0x10077C20, end, count=1000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Transition did not return")
        expected = [
            tick,
            word(state + 40),
            word(state + 44),
            byte(state + 48),
            word(state + 56),
            word(render + 748),
            byte(render + 0x217),
        ]
        if expected != row:
            raise ValueError(f"Tick {tick}: original {expected}, native {row}")
    if events != [
        (0, 0x100297B0, 1),
        (0, 0x100297E0, 13),
        (163, 0x10068190, 0),
        (163, 0x10077AD0, 0),
    ]:
        raise ValueError(f"Unexpected event sequence {events}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    rows = subprocess.check_output(
        [str(args.executable.resolve()), "--caution"], text=True
    )
    compare(image, [list(map(int, line.split())) for line in rows.splitlines()])
    print("PASS 164 caution callback ticks, fade alpha, cue and return order")


if __name__ == "__main__":
    main()

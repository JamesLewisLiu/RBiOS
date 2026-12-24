"""Check guest tutorial callbacks in the verified module with isolated movie and sound calls."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def compare(image, trial, frames):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    panel, menu, cabinet, context = 0x20000000, 0x20001000, 0x20002000, 0x20003000
    stack, end = panel + 0x10000, panel + 0x11000
    cpu.mem_map(panel, 0x12000)

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def byte(p):
        return cpu.mem_read(p, 1)[0]

    put(0x10A57F58, menu)
    put(0x10A71078, cabinet)
    put(0x10A71F9C, 1)
    put(menu + 0x1D4, 1)
    put(panel + 0x14, panel)
    put(panel + 0x24, 0x1013E7C0)
    put(panel + 0x30, 0x101)
    put(panel + 0x44, panel + 0x4000)
    put(panel + 0x48, 11)
    put(panel + 0x82C, context)
    put(context + 0x5A, 1)
    put(panel + 0x834, 2 if trial == 0 else 1)
    for i in range(11):
        put(panel + 0x4000 + 4 * i, panel + 0x5000 + 16 * i)
        put(panel + 0x5000 + 16 * i, 0x1018A294)
    for i in range(4):
        put(panel + 0x4C + i * 0x1F0, 0x10294414)
        put(panel + 0x4C + i * 0x1F0 + 0x28, 7)
    events = []

    def hook(cpu, address, size, _):
        sp = cpu.reg_read(SP)
        pop = answer = 0
        if address == 0x10029800:
            if cpu.reg_read(CX) == panel + 0x5010:
                events.append(30)
            pop = 8
        elif address == 0x100297B0 or address == 0x1002B0D0:
            pop = 4
        elif address == 0x10167E10:
            events.append(cpu.reg_read(AX))
        elif address == 0x10167BB0:
            pass
        elif address == 0x100539B0:
            events.append(0x2000 + cpu.reg_read(AX) * 80 + word(sp + 4))
            pop = 4
            answer = 1
        elif address == 0x100297F0:
            if bytes(cpu.mem_read(word(sp + 4), 4)) != b"out\0":
                raise ValueError("Unexpected exit label")
            if cpu.reg_read(CX) == panel + 0x5010:
                events.append(31)
            pop = 12
        elif address == 0x100298F0:
            answer = finished
        else:
            return
        cpu.reg_write(AX, answer)
        cpu.reg_write(SP, sp + 4 + pop)
        cpu.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, hook)
    for tick, (inputs, native) in enumerate(frames):
        yes, no, remaining, finished = inputs
        put(menu + 0x78, remaining)
        put(panel + 0x4C + 2 * 0x1F0 + 0x28, yes)
        put(panel + 0x4C + 3 * 0x1F0 + 0x28, no)
        events.clear()
        put(stack, end)
        cpu.reg_write(SP, stack)
        cpu.reg_write(SI, panel + 0x14)
        cpu.emu_start(0x10008D60, end, count=2000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Callback failed to return")
        original = [
            word(panel + 0x18),
            word(panel + 0x24),
            word(panel + 0x34),
            byte(panel + 0x30),
            byte(panel + 0x830),
            byte(panel + 0x838),
            byte(menu + 0x65),
            byte(panel + 0x4C + 12),
            *events,
        ]
        if original != native:
            raise ValueError(
                f"Case {trial} tick {tick}: original {original}, native {native}"
            )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    output = subprocess.check_output(
        [str(args.executable.resolve()), "--tutorial"], text=True
    )
    cases = {}
    for line in output.splitlines():
        inputs, native = (list(map(int, v.split())) for v in line.split("|"))
        cases.setdefault(inputs[0], []).append((inputs[1:], native))
    if {k: len(v) for k, v in cases.items()} != {0: 37, 914: 35, 915: 35}:
        raise ValueError("Incomplete tutorial branch coverage")
    for trial, frames in cases.items():
        compare(image, trial, frames)
    print("PASS 107 tutorial ticks across yes, no and timeout priority cases")


if __name__ == "__main__":
    main()

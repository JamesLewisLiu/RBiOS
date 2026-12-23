"""Compare card wait callbacks with the verified game module in isolated memory.

Inputs come from the native --guest fixture. Audio, network, movie and cabinet
services use local test responses. No service request or card data is sent.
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
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)

DIGEST = "ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8"


def compare(image, frames):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    intro, button, menu, context = 0x20000000, 0x20001000, 0x20002000, 0x20003000
    stack, end = 0x20010000, 0x20011000
    cpu.mem_map(intro, 0x12000)

    def put(address, value):
        cpu.mem_write(address, struct.pack("<I", value))

    def word(address):
        return int.from_bytes(cpu.mem_read(address, 4), "little")

    def byte(address):
        return cpu.mem_read(address, 1)[0]

    put(0x10A57F58, menu)
    put(0x10A71078, context + 0x1000)
    put(0x10A74364, context + 0x2000)
    put(0x12477E60, 0)
    put(menu + 0x1D4, 1)
    put(intro + 0x14, intro)
    put(intro + 0x18, 0x10144280)
    put(intro + 0x2C, 1)
    put(intro + 0x30, 0x101)
    put(intro + 0x44, context)
    put(intro + 0x48, context + 0x3000)
    put(intro + 0x4C, 3)
    put(intro + 0x50, button)
    put(intro + 0x58, 0xFFFFFFFF)
    put(button, 0x10294414)
    put(button + 12, 1)
    events = []

    def hook(cpu, address, size, _):
        if address == 0x101664E0:
            events.append(19 if cpu.reg_read(CX) & 255 else 18)
            return
        if address not in responses:
            return
        value, pop = responses[address]
        sp = cpu.reg_read(SP)
        if address == 0x1006BC80:
            events.append(cpu.reg_read(AX))
        elif address == 0x100B1610:
            if byte(word(sp + 4)):
                raise ValueError("Expected empty guest identifier")
            events.append(21)
        elif address == 0x100297F0:
            if bytes(cpu.mem_read(word(sp + 4), 4)) != b"out\0":
                raise ValueError("Unexpected movie label")
            events.append(20)
        cpu.reg_write(AX, value)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 4 + pop)

    cpu.hook_add(UC_HOOK_CODE, hook)
    for inputs, native in frames:
        trial, edge, remaining, present, finished, status = inputs
        responses = {
            0x100A5FA0: (1, 0),
            0x100B1610: (0, 0),
            0x1006BC80: (0, 0),
            0x100297F0: (0, 12),
            0x100298F0: (finished, 0),
            0x100B15A0: (status, 0),
            0x100B1580: (45, 0),
            0x100AFC30: (42, 0),
        }
        events.clear()
        put(button + 0x28, edge)
        put(menu + 0x78, remaining)
        put(context + 0x2010, present)
        put(stack, end)
        cpu.reg_write(SP, stack)
        cpu.reg_write(SI, intro + 0x14)
        cpu.emu_start(0x10008D60, end, count=2000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Card callback did not return")
        original = [
            word(intro + 0x28),
            word(intro + 0x2C),
            byte(intro + 0x30),
            word(intro + 0x24),
            byte(intro + 0x54),
            word(intro + 0x58),
            byte(button + 12),
            word(context + 0x60),
            word(context + 0x64),
            *events,
        ]
        if original != native:
            raise ValueError(
                f"Trial {trial}, inputs {inputs}: expected {original}, got {native}"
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
        [str(args.executable.resolve()), "--guest"], text=True
    )
    cases = {}
    for line in output.splitlines():
        inputs, native = (list(map(int, v.split())) for v in line.split("|"))
        cases.setdefault(inputs[0], []).append((inputs, native))
    if {k: len(v) for k, v in cases.items()} != {0: 6, 909: 4, 910: 2}:
        raise ValueError("Incomplete guest branch coverage")
    for frames in cases.values():
        compare(image, frames)
    print("PASS 12 card-wait frames across guest, simultaneous card and timeout routes")


if __name__ == "__main__":
    main()

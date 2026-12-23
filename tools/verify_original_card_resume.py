"""Compare 10143EB0 continuation states 1 through 4 without device or service access."""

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


def compare(image, trial, frames):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    intro = 0x20000000
    cpu.mem_map(intro, 0x20000)
    context, controller, movie, row = (intro + n * 4096 for n in range(1, 5))
    stack, end = intro + 0x10000, intro + 0x11000

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def byte(p):
        return cpu.mem_read(p, 1)[0]

    put(0x10A74364, controller)
    put(0x10A71078, controller)
    put(0x1247901C, controller)
    put(controller + 0xD4, controller + 0x200)
    put(controller + 0x208, 123)
    put(intro + 0x14, intro)
    put(intro + 0x18, 0x10143EB0)
    put(intro + 0x2C, 1)
    put(intro + 0x30, 0x101)
    put(intro + 0x44, context)
    put(intro + 0x48, movie + 0x100)
    put(intro + 0x4C, 3)
    put(movie + 0x104, movie)
    put(movie, 0x1018A294)
    put(intro + 0x58, 0xFFFFFFFF)
    put(intro + 0x5C, row)
    put(0x10189714, end + 16)
    events = []
    polls = 0
    admissions = 0

    def hook(cpu, address, size, _):
        nonlocal polls, admissions
        sp = cpu.reg_read(SP)
        pop = answer = 0
        if address == 0x1013EFC0:
            answer = context + 4
        elif address == 0x100B17F0:
            admissions += 1
            if byte(word(sp + 4)) or word(sp + 8) or word(sp + 12):
                raise ValueError("Unexpected admission arguments")
            answer = int(trial != 911)
        elif address == 0x100B1780:
            answer = 3 if not polls else {908: 4, 912: 9, 913: 1}[trial]
            polls += 1
        elif address == 0x100B1720:
            # No identity. Three distinct boolean outputs exercise field order.
            for i, v in enumerate((1, 0, 1)):
                cpu.mem_write(word(sp + 8 + 4 * i), bytes([v]))
        elif address == end + 16:
            dst, src, n = (word(sp + 4 + i * 4) for i in range(3))
            if n != 17 or dst != context + 0x2C:
                raise ValueError("Unexpected copy")
            cpu.mem_write(dst, bytes(cpu.mem_read(src, n)))
        elif address == 0x1006BC80:
            events.append(cpu.reg_read(AX))
        elif address == 0x100297F0:
            if bytes(cpu.mem_read(word(sp + 4), 4)) != b"out\0":
                raise ValueError("Unexpected label")
            events.append(20)
            pop = 12
        elif address == 0x100298F0:
            answer = finished
        elif address == 0x1002B0D0:
            events.append(22)
            pop = 4
        elif address not in (0x100755D0, 0x1002F29A):
            return
        cpu.reg_write(AX, answer)
        cpu.reg_write(SP, sp + 4 + pop)
        cpu.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, hook)
    for tick, (edge, finished, native) in enumerate(frames):
        events.clear()
        put(controller + 0x204, int(edge != 0))
        put(controller + 0x224, int(edge != 0))
        put(controller + 0x23C, int(edge == 2))
        put(stack, end)
        cpu.reg_write(SP, stack)
        cpu.reg_write(SI, intro + 0x14)
        cpu.emu_start(0x10008D60, end, count=2000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Continuation did not return")
        actual = [
            word(intro + 0x28),
            word(intro + 0x2C),
            byte(intro + 0x30),
            word(intro + 0x38),
            byte(intro + 0x54),
            word(intro + 0x58),
            *cpu.mem_read(context + 0x54, 3),
            *events,
        ]
        if actual != native:
            raise ValueError(f"{trial} tick {tick}: original {actual}, native {native}")
    if admissions != 1 or polls != (0 if trial == 911 else 2):
        raise ValueError("Request lifecycle mismatch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    cases = {}
    for line in subprocess.check_output(
        [str(args.executable.resolve()), "--resume"], text=True
    ).splitlines():
        inputs, out = line.split("|")
        trial, edge, finished = map(int, inputs.split())
        cases.setdefault(trial, []).append(
            (edge, finished, list(map(int, out.split())))
        )
    if {k: len(v) for k, v in cases.items()} != {908: 37, 911: 184, 912: 96, 913: 36}:
        raise ValueError("Incomplete continuation coverage")
    for trial, frames in cases.items():
        compare(image, trial, frames)
    print("PASS 353 continuation frames across four isolated request routes")


if __name__ == "__main__":
    main()

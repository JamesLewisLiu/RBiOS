"""Compare guest start callbacks in isolated memory with no EA3 service calls."""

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
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def compare(image, trial, frames):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    scene = 0x20000000
    cpu.mem_map(scene, 0x20000)
    owner, cabinet, credits = scene + 0x1000, scene + 0x2000, scene + 0x3000
    panel = owner + 0x50
    stack, end = scene + 0x10000, scene + 0x11000

    def put(a, v):
        cpu.mem_write(a, struct.pack("<I", v))

    def word(a):
        return int.from_bytes(cpu.mem_read(a, 4), "little")

    def byte(a):
        return cpu.mem_read(a, 1)[0]

    def text(a):
        return bytes(cpu.mem_read(a, 32)).split(b"\0")[0]

    put(scene + 0x118, owner)
    put(scene + 0xEA, 1)
    put(owner, 0x1028EBC4)
    put(owner + 0x14, owner)
    put(owner + 0x18, 0x10147B20)
    put(owner + 0x31, 1)
    put(owner + 0x44, scene + 0x90)
    put(owner + 0x4C, 0xFFFFFFFF)
    put(panel, 0x1028EC0C)
    put(panel + 0x14, scene + 0x90)
    put(panel + 0x18, 0x1028D6B4)
    put(panel + 0x3C, 0xFFFFFFFF)
    put(panel + 0x40, panel)
    put(panel + 0x44, 0x10145520)
    put(panel + 0x5D, 1)
    for i in range(6):
        p = scene + 0x4000 + i * 0x200
        put(panel + 0x78 + i * 4, p)
        put(p, 0x10294414)
    put(0x12477D3B, 1)
    put(0x10A71078, cabinet)
    put(0x10A74354, credits)
    put(cabinet + 60, int(trial == 916))
    put(credits + 28, 3)
    query, post, state, cancel = [end + 16 * i for i in range(1, 5)]
    for address, stub in zip(
        (0x10189528, 0x10189550, 0x101895A0, 0x101895B0), (query, post, state, cancel)
    ):
        put(address, stub)
    events = []

    def hook(cpu, address, size, _):
        sp = cpu.reg_read(SP)
        pop = result = 0
        if address == 0x100BEBB0:
            events.append(32)
            pop = 4
        elif address == query:
            if (
                word(sp + 4) != 3
                or text(word(sp + 8)) != b"/coin/start"
                or word(sp + 16) != 4
            ):
                raise ValueError("Unexpected query")
            events.append(34)
            result = 0xFFFFFFFF if trial == 918 else 4
            if trial != 918:
                put(word(sp + 12), int(trial in (914, 916)))
        elif address == post:
            if word(sp + 4) != 1:
                raise ValueError("Unexpected selector")
            events.append({b"/coin/start": 35, b"/coin/sfree": 36}[text(word(sp + 8))])
        elif address in (state, cancel):
            if text(word(sp + 4)) != b"/opt/eacoin/slot1/player":
                raise ValueError("Unexpected slot")
            events.append(37 if address == state else 38)
            result = 2 if trial == 917 else 0xFFFFFFF1
        elif address == 0x100AFC30:
            result = 42
        elif address not in (0x10166A40, 0x1005DB70):
            return
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp + 4 + pop)
        cpu.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, hook)
    for tick, native in enumerate(frames):
        events.clear()
        put(scene + 0x7C, tick)
        for entry, obj in ((0x100BF390, scene), (0x10147BB0, owner)):
            cpu.reg_write(CX, obj)
            cpu.reg_write(SP, stack)
            put(stack, end)
            cpu.emu_start(entry, end, count=3000)
            if cpu.reg_read(IP) != end:
                raise ValueError("Callback did not return")
        actual = [
            word(scene + 0x68),
            word(owner + 0x18),
            word(owner + 0x24),
            byte(owner + 0x48),
            word(owner + 0x4C),
            word(panel + 0x44),
            word(panel + 0x50),
            byte(panel + 0x38),
            word(panel + 0x3C),
            word(panel + 0x60),
            byte(0x12477D3B),
            *events,
        ]
        if actual != native:
            raise ValueError(f"{trial} tick {tick}: original {actual}, native {native}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    cases = {}
    for line in subprocess.check_output(
        [str(args.executable.resolve()), "--credit"], text=True
    ).splitlines():
        trial, row = line.split("|")
        cases.setdefault(int(trial), []).append(list(map(int, row.split())))
    if {k: len(v) for k, v in cases.items()} != {i: 3 for i in range(914, 919)}:
        raise ValueError("Incomplete guest start coverage")
    for trial, frames in cases.items():
        compare(image, trial, frames)
    print("PASS 15 isolated guest start ticks across five credit scenarios")


if __name__ == "__main__":
    main()

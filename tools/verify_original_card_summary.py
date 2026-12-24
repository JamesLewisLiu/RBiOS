"""Compare the card panel's four chart counters and equipment stats in isolated memory.

The verified PE image is read only from disk. In-memory test inputs match
OriginalGameDataTests.cpp. No identity or cabinet state is accessed.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EBX as BX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EDX as DX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_EDI as DI,
    UC_X86_REG_EBP as BP,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW,
)
from verify_original_guest import DIGEST


def original(image, scenario):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    panel = 0x20000000
    cpu.mem_map(panel, 0x400000)
    stack, items, songs, records, music = (
        0x20002000,
        0x20004000,
        0x20008000,
        0x20020000,
        0x20100000,
    )

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def run(start, end):
        cpu.reg_write(SP, stack)
        cpu.emu_start(start, end, count=500000)
        if cpu.reg_read(IP) != end:
            raise ValueError("Unexpected function boundary")

    put(0x10A71060, items)
    put(0x10A71070, music)
    put(0x10A71074, records)
    put(items + 4, songs)
    catalog = 0x101B4198
    cpu.mem_write(catalog, bytes(945 * 556))
    for i in range(945):
        put(catalog + i * 556, i)
        put(music + 0x1EBE30 + i * 144, 5)
    for i, category in ((42, 3), (43, 3), (44, 2)):
        put(catalog + i * 556 + 480, category)
    put(catalog + 43 * 556 + 484, 1)
    put(records + 4 + 148 * (43 + 945 * 3) + 140, 2)
    put(records + 4 + 148 * 42 + 56, 4)
    put(records + 4 + 148 * 42 + 76, 1)
    put(records + 4 + 148 * (44 + 945) + 12, 3)
    if scenario == 2:
        put(songs + 44 * 24 + 12, 2)
        put(songs + 44 * 24 + 8, 8)
    put(stack + 0x48, records)
    put(stack + 0x8C, int(scenario != 0))
    for i in range(4):
        put(stack + 0x6C + 4 * i, 1 << i)
    cpu.reg_write(BP, panel)
    cpu.reg_write(BX, 0)
    cpu.reg_write(DI, catalog)
    run(0x10130C15, 0x10130E10)
    result = [word(panel + 0x2A4 + i * 4) for i in range(12)]
    end = panel + 0x1800
    put(stack, end)
    for i in range(1, 5):
        put(stack + 4 * i, 0)
    cpu.mem_write(0x10240F18, bytes(136 * 24))
    for i in range(4):
        base = items + 0x1000 + i * 0x400
        put(items + 0x28 + 4 * i, base)
        if not i:
            put(base + 24 + 12, 1)
            cpu.mem_write(base + 24 + 21, bytes([int(scenario != 0)]))
    for i, (hp, hit) in enumerate(((5, 9), (12, 2))):
        cpu.mem_write(0x10240F18 + 24 * i, struct.pack("<6I", 9, i, 0, hit, hp, 0))
    for address in (0x100ABB20, 0x100AB810):
        put(stack + 12, 0)  # Each helper reuses the rank argument as scratch.
        for reg in (AX, CX, DX):
            cpu.reg_write(reg, 0)
        run(address, end)
        result.append(cpu.reg_read(AX))
    for i in range(1, 99):
        put(0x10241BD8 + 12 * i, 38 if i == 1 else 10000)
    cpu.reg_write(UC_X86_REG_FPCW, 0x37F)
    cpu.reg_write(SI, panel + 0x1000)
    cpu.reg_write(DI, panel + 0x1004)
    put(stack + 4, 19)
    run(0x100ABE30, end)
    result.extend(
        [
            word(panel + 0x1000),
            int(struct.unpack("<f", cpu.mem_read(panel + 0x1004, 4))[0] * 130),
        ]
    )
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    out = subprocess.check_output(
        [str(args.executable.resolve()), "--summary"], text=True
    )
    native = [list(map(int, line.split())) for line in out.splitlines()]
    expected = [original(image, scenario) for scenario in range(3)]
    if expected != native:
        raise ValueError(f"Original {expected}, native {native}")
    print("PASS 48 summary fields across guest, card and fourth-chart unlock cases")


if __name__ == "__main__":
    main()

"""Compare 1008D5E0 including its original sorting routine in isolated memory.

Synthetic chart data is identical to OriginalGameDataTests.cpp. The only
intercepted function is memset. No filesystem operations run in the module.
"""

import argparse
import hashlib
import struct
import subprocess
from pathlib import Path
import pefile
from verify_original_guest import DIGEST
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW as CW,
)


def original(image, grade):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    cpu.mem_map(0, 0x1000)
    music, records, player, stack, end = (
        0x20000000,
        0x20300000,
        0x20400000,
        0x204F0000,
        0x204FF000,
    )
    cpu.mem_map(music, 0x500000)

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    for address, pointer in [
        (0x10A71070, music),
        (0x10A71074, records),
        (0x10A71068, player),
    ]:
        put(address, pointer)
    put(player + 24, grade)
    cpu.mem_write(0x101B4198, bytes(945 * 556))
    for i in range(180):
        cat = 0x101B4198 + 556 * i
        put(cat, i)
        put(cat + 480, 3)
        put(cat + 460, (i % 15 + 1) | ((i % 15 + 1) << 8) | (0xFF << 16))
        rule = music + 0x1EBE18 + 144 * i
        put(rule + 24, 5)
        for j in range(4):
            put(rule + 28 + 4 * j, -1)
        if i % 3 == 0:
            v = music + 4 + 8 * (grade + 240 * i)
            put(v, 6500 + i % 6 * 100)
            put(v + 4, 10)
        if i % 7 == 0:
            v = records + 4 + 148 * i
            put(v + 8, 2)
            put(v + 12, 3)
            put(v + 20, 8500)

    def memset(u, a, n, _):
        sp = u.reg_read(SP)
        dst = word(sp + 4)
        u.mem_write(dst, bytes([word(sp + 8)]) * word(sp + 12))
        u.reg_write(AX, dst)
        u.reg_write(SP, sp + 4)
        u.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, memset, begin=0x10033A90, end=0x10033A90)
    cpu.reg_write(SP, stack)
    cpu.reg_write(CW, 0x37F)
    put(stack, end)
    put(stack + 4, music)
    try:
        cpu.emu_start(0x1008D5E0, end, count=8000000)
    except Exception as e:
        raise RuntimeError(f"Session trace stopped at {cpu.reg_read(IP):08x}") from e
    if cpu.reg_read(IP) != end:
        raise ValueError("Incomplete guest sort")
    return [
        word(music + 0x1EBE20 + i * 144 + 4 * j) for i in range(180) for j in range(2)
    ]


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
        [str(args.executable.resolve()), "--guest-session"], text=True
    ).splitlines()
    if len(rows) != 4:
        raise ValueError("Missing guest grade cases")
    for grade, line in zip((0, 23, 47, 59), rows):
        actual = list(map(int, line.split()))
        expected = original(image, grade)
        if actual != expected:
            mismatches = [
                (i, x, y) for i, (x, y) in enumerate(zip(expected, actual)) if x != y
            ]
            raise ValueError(
                f"Grade {grade}: {len(mismatches)} mismatches, first differences {mismatches[:8]}"
            )
    print("PASS 1440 guest chart assignments across four grades including ties")


if __name__ == "__main__":
    main()

"""Compare 10132190 through 10133F7F with the native common panel fixture.

Run only the verified module's descriptor construction in isolated memory.
External calls, allocator, movie lookups and registration are test doubles.
No game file, platform library or original executable is launched.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import capstone
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
)

DIGEST = "ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8"


def trace(raw):
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(
        0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    )
    panel = 0x20000000
    cpu.mem_map(panel, 0x400000)
    stack = panel + 0x3F0000
    heap = panel + 0x10000

    def put(address, value):
        cpu.mem_write(address, struct.pack("<I", value))

    def word(address):
        return int.from_bytes(cpu.mem_read(address, 4), "little")

    def string(address):
        if not address:
            return ""
        return bytes(cpu.mem_read(address, 64)).split(b"\0")[0].decode("ascii")

    def allocate(size):
        nonlocal heap
        address = heap
        heap += (size + 15) & ~15
        return address

    cpu.reg_write(CX, panel)
    cpu.reg_write(SP, stack)
    put(stack + 8, 21)
    put(panel, 0x1028F13C)
    head = allocate(12)
    put(panel + 0x5C, head)
    put(head, head)
    put(head + 4, head)
    movies = {0: 0}
    sizes = {}
    parts = {}
    buttons = []
    rows = []
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

    def hook(cpu, address, size, _):
        if cpu.mem_read(address, 1)[0] not in (0xE8, 0xFF):
            return
        ins = next(decoder.disasm(bytes(cpu.mem_read(address, size)), address))
        if ins.mnemonic != "call":
            return
        sp = cpu.reg_read(SP)
        owner = cpu.reg_read(CX)
        x, y, z = (word(sp + i) for i in (0, 4, 8))
        pop = result = 0
        if address == 0x101325DE:
            table = allocate(4 * z)
            put(x, table)
            put(x + 4, z)
            for i in range(z):
                desc = y + 20 * i
                movie = allocate(8)
                put(movie, 0x1018A294)
                movies[movie] = i + 1
                put(table + 4 * i, movie)
                rows.append(
                    f"movie {string(word(desc+4))} {word(sp+12)+word(desc+8)} {word(desc+12)}"
                )
            pop = 16
        elif ins.op_str == "0x1002f35d":
            result = allocate(x)
            put(result, {0xD8: 0x10293C64, 0x1F0: 0x10294414, 0x5C: 0x10293A5C}[x])
            sizes[result] = x
        elif ins.op_str in ("0x10071440", "0x1005ddf0"):
            result = owner
        elif ins.op_str == "0x100044d0":
            result = allocate(12)
            for offset, value in enumerate((x, y, word(z))):
                put(result + 4 * offset, value)
            pop = 12
        elif ins.op_str == "0x10004510":
            if owner != panel + 0x48:
                raise ValueError("Unexpected list")
        elif ins.op_str == "0x10029920" or address in (
            0x10132F88,
            0x10132FAD,
            0x10132FBF,
        ):
            pop = 4
        elif ins.op_str == "dword ptr [0x10189720]":
            pass
        elif owner and owner in movies:
            pop = 4
        elif owner in sizes and owner not in parts:
            if sizes[owner] == 0x1F0:
                parts[owner] = (word(x) + 1, string(word(x + 4)), word(x + 8) + 1)
                buttons.append(owner)
                pop = 8
            else:
                extra = word(x + 8)
                if sizes[owner] == 0x5C:
                    put(owner + 0x1C, extra)
                parts[owner] = (
                    movies[word(x)],
                    string(word(x + 4)),
                    movies[extra] if sizes[owner] == 0x5C else string(extra),
                )
                pop = 4
            result = 1
        else:
            raise ValueError(f"Unexpected call at {address:08x}")
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp + pop)
        cpu.reg_write(IP, address + size)

    cpu.hook_add(UC_HOOK_CODE, hook)
    cpu.emu_start(0x10132190, 0x10133F7F, count=50000)
    if cpu.reg_read(IP) != 0x10133F7F:
        raise ValueError("Did not reach text initialization")
    order = []
    node = word(head)
    while node != head and len(order) < 70:
        order.append(word(node + 8))
        node = word(node)
    if node != head or len(order) != 70 or len(buttons) != 4:
        raise ValueError("Bad registration list")
    for obj in order + buttons:
        offset = next(i for i in range(0x8C, 0x1C0, 4) if word(panel + i) == obj)
        rows.append(" ".join(map(str, (offset, *parts[obj]))).rstrip())
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    expected = trace(args.module.read_bytes())
    actual = subprocess.check_output(
        [str(args.executable.resolve()), "--common-panel"], text=True
    ).splitlines()
    if len(actual) != len(expected):
        raise ValueError(f"Record count {len(actual)} vs {len(expected)}")
    for index, (left, right) in enumerate(zip(expected, actual)):
        if left != right.rstrip():
            raise ValueError(f"Row {index}: expected {left!r}, got {right!r}")
    print(f"PASS {len(expected)} common panel descriptors and registration order")


if __name__ == "__main__":
    main()

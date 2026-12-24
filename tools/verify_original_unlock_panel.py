"""Compare mode unlock descriptors with 1012DFB0 in the verified module.

The initializer runs against isolated movie, allocation, font and list
services. Only descriptor values are compared, not rendered output.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import pefile
import capstone
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def trace(image):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    panel = 0x20000000
    cpu.mem_map(panel, 0x400000)
    stack = panel + 0x3F0000
    heap = panel + 0x10000

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def text(p):
        return bytes(cpu.mem_read(p, 64)).split(b"\0")[0].decode("ascii")

    def alloc(n):
        nonlocal heap
        p = heap
        heap += (n + 15) & ~15
        if heap >= stack - 4096:
            raise ValueError("Fixture heap limit")
        return p

    cpu.reg_write(CX, panel)
    cpu.reg_write(SP, stack)
    put(stack + 4, 18)
    put(panel, 0x1028F17C)
    for field in (panel + 0x5C, 0x124A3EFC):
        head = alloc(12)
        put(field, head)
        put(head, head)
        put(head + 4, head)
    movies = {}
    records = []
    parts = []
    decoder = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

    def hook(cpu, address, size, _):
        if cpu.mem_read(address, 1)[0] not in (0xE8, 0xFF):
            return
        ins = next(decoder.disasm(bytes(cpu.mem_read(address, size)), address))
        if ins.mnemonic != "call":
            return
        sp = cpu.reg_read(SP)
        owner = cpu.reg_read(CX)
        x, y, z = (word(sp + 4 * i) for i in range(3))
        pop = result = 0
        if ins.op_str == "0x10066d20":
            table = alloc(z * 4)
            put(x, table)
            put(x + 4, z)
            for j in range(z):
                desc = y + j * 20
                obj = alloc(8)
                put(obj, 0x1018A294)
                movies[obj] = len(movies) + 1
                put(table + j * 4, obj)
                if word(desc) != 13:
                    raise ValueError("Unexpected archive")
                records.append(
                    [
                        "movie",
                        text(word(desc + 4)),
                        word(sp + 12) + word(desc + 8),
                        word(desc + 12),
                    ]
                )
            pop = 16
        elif ins.op_str == "0x1002f35d":
            result = alloc(x)
            put(
                result,
                {
                    0x5C: 0x10293A5C,
                    0xD8: 0x10293C64,
                    0xB4: 0x1028F514,
                    0x4BC: 0x102939C8,
                    0x1F0: 0x10294414,
                }[x],
            )
        elif ins.op_str in ("0x10071440", "0x100757d0", "0x1005ddf0"):
            result = owner
        elif ins.op_str == "0x10129410":
            result = cpu.reg_read(SI)
        elif ins.op_str == "0x100044d0":
            result = alloc(12)
            for i, value in enumerate((x, y, word(z))):
                put(result + 4 * i, value)
            pop = 12
        elif ins.op_str in ("0x10004510", "0x100238f0", "0x10023770", "0x10033a90"):
            pass
        elif address == 0x1012E644:
            records.append(
                ["cover", movies[word(x)], text(word(x + 4)), movies[word(x + 8)]]
            )
            pop = 4
        elif address == 0x1012E8E4:
            parts.append((owner, len(records)))
            records.append(["part", movies[word(x)], text(word(x + 4))])
            pop = 4
        elif address == 0x1012E93E:
            put(owner + 0xB8, x)
            pop = 4
        elif address == 0x1012EA39:
            records.append(
                ["caption", x, y, movies[z], text(word(sp + 12)), word(sp + 16)]
            )
            pop = 32
        elif address == 0x1012EAB6:
            result, pop = owner, 16
        elif address == 0x1012ECBC:
            cpu.mem_write(x, bytes(cpu.mem_read(y, z)))
        elif address == 0x1012EE23:
            records.append(
                [
                    "text",
                    movies[word(owner + 0x45C)],
                    text(owner + 0x460),
                    word(owner + 16),
                    word(owner + 20),
                    word(owner + 24),
                ]
            )
            pop = 8
        elif address == 0x1012EEC9:
            records.append(["button", movies[x], text(y), movies[z]])
            pop = 12
        elif address == 0x1012EEE8:
            pass
        else:
            raise ValueError(f"Unexpected call at {address:08x}")
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp + pop)
        cpu.reg_write(IP, address + size)

    cpu.hook_add(UC_HOOK_CODE, hook)
    cpu.emu_start(0x1012DFB0, 0x1012EF1F, count=50000)
    if cpu.reg_read(IP) != 0x1012EF1F:
        raise ValueError("Initializer did not finish")
    for obj, index in parts:
        records[index].extend([word(obj + 0xB8), word(obj + 0xD4)])
    return [" ".join(map(str, row)) for row in records]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    expected = trace(pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    native = subprocess.check_output(
        [str(args.executable.resolve()), "--unlock"], text=True
    ).splitlines()
    if len(expected) != 55 or len(native) != 55:
        raise ValueError((len(expected), len(native)))
    for i, (left, right) in enumerate(zip(expected, native)):
        if left != right:
            raise ValueError(f"Row {i}: expected {left!r}, got {right!r}")
    print("PASS 55 mode unlock descriptors and registration order")


if __name__ == "__main__":
    main()

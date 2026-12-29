"""Compare common panel registration and grade selection with the native fixture.

Run the verified module's descriptor construction and 10129660 in isolated memory.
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
    UC_X86_REG_EDI as DI,
    UC_X86_REG_ESI as SI,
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
    rank_head = allocate(12)
    put(panel + 0x7C, rank_head)
    put(rank_head, rank_head)
    put(rank_head + 4, rank_head)
    movies = {0: 0}
    sizes = {}
    parts = {}
    buttons = []
    details = {}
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
        elif ins.op_str == "0x100248c0":
            result, pop = owner, 16
        elif ins.op_str == "0x10024800":
            result, pop = owner, 4
        elif ins.op_str == "0x100757d0":
            result = owner
        elif ins.op_str in ("0x10033a90", "0x100755d0"):
            pass
        elif address == 0x101341C5:
            cpu.mem_write(x, bytes(cpu.mem_read(y, z)))
        elif address == 0x10134222:
            details[owner] = [
                "text",
                string(owner + 0x460),
                movies[word(owner + 0x45C)],
                word(owner + 16),
                word(owner + 20),
                word(owner + 24),
            ]
            pop = 8
        elif ins.op_str == "0x100720a0":
            result = cpu.reg_read(SI)
        elif address == 0x10134F53:
            details[owner] = ["grade", movies[x], string(y), z, word(sp + 12)]
            pop = 16
        elif ins.op_str == "0x10071dc0":
            details[cpu.reg_read(AX)][-1] = 9
        elif sizes.get(owner) == 0x384:
            # 10071FE0 takes a descriptor, 10072330 takes eight stack arguments.
            if address == 0x101349B7:
                args = [word(x + 4 * i) for i in range(9)]
                pop = 4
            else:
                args = [word(sp + 4 * i) for i in range(8)]
                args.insert(7, 25)
                pop = 32
            field = next(i for i in range(0x1C0, 0x290, 4) if word(panel + i) == owner)
            movie, width, spacing, level, path, fmt, pad, opacity, flags = args
            details[owner] = [
                "number",
                field,
                movies[movie],
                width,
                spacing,
                level,
                string(path),
                string(fmt) % 0,
                pad & 255,
                opacity,
                flags & 3,
                0,
            ]
            result = 1
        elif ins.op_str == "0x1002f35d":
            result = allocate(x)
            put(
                result,
                {
                    0xD8: 0x10293C64,
                    0x1F0: 0x10294414,
                    0x5C: 0x10293A5C,
                    0x4BC: 0x102939C8,
                    0x384: 0x10293BCC,
                    0x68: 0x1028F4D4,
                }[x],
            )
            sizes[result] = x
        elif ins.op_str in ("0x10071440", "0x1005ddf0"):
            result = owner
        elif ins.op_str == "0x100044d0":
            result = allocate(12)
            for offset, value in enumerate((x, y, word(z))):
                put(result + 4 * offset, value)
            pop = 12
        elif ins.op_str == "0x10004510":
            if owner not in (panel + 0x48, panel + 0x68):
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

    construction = cpu.hook_add(UC_HOOK_CODE, hook)
    cpu.emu_start(0x10132190, 0x10134FE3, count=50000)
    if cpu.reg_read(IP) != 0x10134FE3:
        raise ValueError("Did not reach final panel reset")

    def registrations(head, count):
        order = []
        node = word(head)
        while node != head and len(order) < count:
            order.append(word(node + 8))
            node = word(node)
        if node != head or len(order) != count:
            raise ValueError("Bad registration list")
        return order

    primary = registrations(head, 94)
    order = primary[:-1] + registrations(rank_head, 32) + primary[-1:]
    if len(buttons) != 4:
        raise ValueError("Bad button count")
    for obj in order[:70] + buttons:
        offset = next(i for i in range(0x8C, 0x1C0, 4) if word(panel + i) == obj)
        rows.append(" ".join(map(str, (offset, *parts[obj]))).rstrip())
    rows.extend(" ".join(map(str, details[obj])) for obj in order[70:])
    cpu.hook_del(construction)

    # 10129660 selects the movie and frame before calling BM2D. Intercept
    # list reset, SetFrame and Stop but retain every original selector branch.
    grade, clips = allocate(104), allocate(20)
    put(grade + 20, clips)
    put(grade + 24, 5)
    for index in range(5):
        put(clips + 4 * index, allocate(16))
    frames = []

    def select(cpu, address, size, _):
        sp = cpu.reg_read(SP)
        if address == 0x10129667:
            pass
        elif address == 0x101296E7:
            assert word(sp + 4) == word(sp + 8) == 1
            movie = cpu.reg_read(CX)
            assert word(grade + 100) == movie
            index = next(i for i in range(5) if word(clips + i * 4) == movie)
            frames.append(f"{index} {word(sp)}")
            cpu.reg_write(SP, sp + 12)
        elif address == 0x101296F1:
            assert cpu.reg_read(CX) == word(grade + 100) and word(sp) == 0
            cpu.reg_write(SP, sp + 4)
        else:
            return
        cpu.reg_write(IP, address + size)

    cpu.hook_add(UC_HOOK_CODE, select)
    samples = [*range(72), 127, 255, 65535, 0x7fffffff]
    for value in samples:
        cpu.reg_write(SP, stack)
        cpu.reg_write(AX, value)
        cpu.reg_write(DI, grade)
        cpu.emu_start(0x10129660, 0x101296F8, count=100)
        assert cpu.reg_read(IP) == 0x101296F8 and cpu.reg_read(SP) == stack
        assert word(grade + 96) == value
    assert len(frames) == len(samples)
    return rows, samples, frames


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    expected, samples, frames = trace(args.module.read_bytes())
    actual = subprocess.check_output(
        [str(args.executable.resolve()), "--common-panel"], text=True
    ).splitlines()
    if len(actual) != len(expected):
        raise ValueError(f"Record count {len(actual)} vs {len(expected)}")
    for index, (left, right) in enumerate(zip(expected, actual)):
        if left != right.rstrip():
            raise ValueError(f"Row {index}: expected {left!r}, got {right!r}")
    print(f"PASS {len(expected)} common panel descriptors and registration order")
    selected = subprocess.check_output(
        [str(args.executable.resolve()), "--panel-grade"],
        input="".join(f"{v}\n" for v in samples), text=True
    ).splitlines()
    if selected != frames:
        raise ValueError("Grade movie or stopped frame mismatch")
    print(f"PASS {len(frames)} grade selections across five movies and fallback")


if __name__ == "__main__":
    main()

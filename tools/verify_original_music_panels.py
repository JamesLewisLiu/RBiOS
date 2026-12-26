"""Compare the original selection panel pool with its native allocation graph.

The pinned module runs only in isolated memory. The fixture supplies allocation,
AFP movie handles, text metrics and a bounded set of string helpers.
"""
import argparse
import bisect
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
    UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def trace(image):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    heap, stack, end = 0x20000000, 0x20700000, 0x207F0000
    u.mem_map(heap, 0x800000)
    blocks, movies, descriptions = [], {}, []

    def put(p, v):
        u.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def string(p):
        return bytes(u.mem_read(p, 128)).split(b"\0", 1)[0]

    def alloc(size):
        nonlocal heap
        p = heap
        heap += (size + 15) & ~15
        if heap >= stack - 0x10000:
            raise RuntimeError("Fixture heap exceeded")
        blocks.append((p, size))
        return p

    for i, field in enumerate((0x10189720, 0x10189714, 0x101891EC)):
        put(field, end + 16 + 4*i)
    put(0x124A3EE8, end + 0x200)
    put(end + 0x200, 0x124A3EE8)
    put(0x124A3EFC, end + 0x100)
    put(end + 0x100, end + 0x100)
    put(end + 0x104, end + 0x100)
    # Return a unit advance for the fixture's style-13 space.
    u.mem_write(end + 64, bytes((0xD9, 0xE8, 0xC2, 8, 0)))
    u.reg_write(CW, 0x37F)

    def hook(u, address, size, _):
        sp = u.reg_read(SP)
        owner = u.reg_read(CX)
        ret, a, b, c, d = (word(sp + 4*i) for i in range(5))
        result = pop = 0
        if address in (0x1002F218, 0x1002F35D):
            result = alloc(a)
        elif address == 0x10066D20:
            table = alloc(4*c)
            put(a, table)
            put(a+4, c)
            for i in range(c):
                row = b + i*20
                key = string(word(row+4)).decode("ascii")
                handle = end + 0x1000 + len(movies)*16
                put(handle, 0x1018A294)
                put(table+4*i, handle)
                movies[handle] = len(movies)+12
                descriptions.append((word(row), key, d+word(row+8), word(row+12), word(row+16)&255))
            result, pop = 1, 16
        elif address == 0x10033A90:
            u.mem_write(a, bytes([b & 255])*c)
            result = a
        elif address in (end + 16, end + 20):
            src = string(b)
            if len(src) >= c:
                raise ValueError("Unexpected string length")
            u.mem_write(a, src+b"\0")
            result = a
        elif address == end + 24:
            if word(sp+20):
                u.mem_write(word(sp+20), b" \0\0\0")
            result, pop = 2, 24
        elif address in (0x10030866, 0x100307FE, 0x1002F9B6):
            src = string(c)
            if len(src) >= b or b > 128 or b"%" in src:
                raise ValueError("Unexpected format")
            u.mem_write(a, src+b"\0")
            result = len(src) if address == 0x1002F9B6 else 0
        elif address == 0x100316CB:
            if word(c) != 0:
                raise ValueError("Unexpected wide format")
            put(a, 0)
        elif address == 0x1002F427:
            if a:
                raise ValueError("Unexpected deallocation")
        elif address == 0x10075D70:
            if a != 13:
                raise ValueError(f"Unexpected caption style {a}")
            u.reg_write(IP, end + 64)
            return
        elif address == 0x1002B0D0:
            put(owner+4, a)
            pop = 4
        elif address == 0x1002B640:
            result = word(owner+4)
        elif address == 0x1002B250:
            pop = 8
        elif address == 0x1002B580:
            pop = 4
        elif address == 0x100297E0:
            pop = 12
        elif address == 0x10029920:
            if string(a) in (b"card_00", b"card_01", b"card_03"):
                result = a
            pop = 4
        elif address == 0x10029E70:
            if string(owner) != b"card_00":
                raise ValueError("Unexpected origin")
            put(a, 166)
            put(b, 864)
            pop = 8
        elif address in (0x10029EE0, 0x10029F20, 0x1002A030, 0x1002A070):
            marker, result = {
                0x10029EE0: (b"card_03", 494), 0x10029F20: (b"card_01", 1018),
                0x1002A030: (b"card_00", 170), 0x1002A070: (b"card_00", 90)
            }[address]
            if string(owner) != marker:
                raise ValueError("Unexpected grid anchor")
        else:
            raise ValueError(hex(address))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    for addr in (0x1002F218, 0x1002F35D, 0x10066D20, 0x10033A90, end + 16,
                 end + 20, end + 24, 0x10030866, 0x100307FE, 0x1002F9B6,
                 0x100316CB, 0x1002F427, 0x10075D70, 0x1002B0D0, 0x1002B640, 0x1002B250, 0x1002B580,
                 0x100297E0, 0x10029920, 0x10029E70, 0x10029EE0, 0x10029F20,
                 0x1002A030, 0x1002A070):
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def run(pc, owner=0, *args):
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(AX, 42)
        u.reg_write(CX, owner)
        for index, arg in enumerate(args):
            put(stack+4+index*4,arg)
        try:
            u.emu_start(pc, end, count=5000000)
        except Exception as exc:
            sp = u.reg_read(SP)
            raise RuntimeError(f"Original call stopped at {u.reg_read(IP):08x}, stack {sp:08x}") from exc
        if u.reg_read(IP) != end or u.reg_read(SP) != stack+4+4*len(args):
            raise RuntimeError("Panel procedure did not return cleanly")

    run(0x10184230)
    run(0x10184260)
    run(0x10125EF0)
    before = (len(blocks), len(movies))
    run(0x10125EF0)
    if before != (len(blocks), len(movies)):
        raise ValueError("Pool was rebuilt on re-entry")
    folder = alloc(0x99C24)
    run(0x10125CC0, 0, folder)
    run(0x10125BB0, folder, 7, 57)
    run(0x10125A60, folder)
    if len(blocks) != 1983 or len(movies) != 481:
        raise ValueError("Unexpected view pool or folder size")
    if descriptions[:480] != descriptions[:8]*60 or descriptions[-1] != (42, "card_all", 89, 1, 0):
        raise ValueError("Unexpected movie descriptors")
    if word(0x1036C994) != blocks[0][0]+4 or word(0x1036C998) or word(0x1036C99C) != 60:
        raise ValueError("Unexpected free list")
    if word(0x124A3F00) != 60 or word(0x12476A40) != 1:
        raise ValueError("Unexpected jacket list or owner count")
    result = [" ".join(map(str, row)) for row in descriptions[:8]]
    starts = [addr for addr, _ in blocks]
    for addr, length in blocks:
        data = u.mem_read(addr, length)
        for offset in range(0, length-3, 4):
            value = struct.unpack_from("<I", data, offset)[0]
            if value in movies:
                token = movies[value]
            elif value == end+0x100:
                token = 0xFFFF0000
            elif starts[0] <= value < heap:
                index = bisect.bisect_right(starts, value)-1
                delta = value-starts[index]
                if delta >= blocks[index][1]:
                    raise ValueError("Unexpected guest pointer")
                if addr == folder and 477792 <= offset < 492912:
                    if starts[index] != folder:
                        raise ValueError("Nonlocal folder record")
                    token = delta
                else:
                    if delta > 65535:
                        raise ValueError("Unrepresentable offset")
                    token = ((index+1)<<16) | delta
            else:
                continue
            struct.pack_into("<I", data, offset, token)
        result.append(f"{length} {hashlib.md5(data).hexdigest()}")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    expected = trace(pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    actual = subprocess.check_output(
        [str(args.executable.resolve()), "--music-panels"], text=True
    ).splitlines()
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    for i, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            raise ValueError(f"Row {i}: original {left}, native {right}")
    print("PASS 60 music views, 481 movies, 3780 folder records and 1983 normalized blocks")


if __name__ == "__main__":
    main()

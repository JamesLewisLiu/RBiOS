"""Check both tutorial players using the original 100BE2D0 branch and synthetic owners."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)
from verify_original_guest import DIGEST


def compare(image, rows):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    base = 0x20000000
    cpu.mem_map(base, 0x30000)
    stages, items = base + 0x10000, base + 0x14000
    end, stack = base + 0x20000, base + 0x28000

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def string(p):
        return bytes(cpu.mem_read(p, 64)).split(b"\0")[0]

    put(0x10A71058, stages)
    put(0x10A71060, items)
    put(0x12478FF0, 0)
    for i, owner in enumerate((0x10A7105C, 0x10A71068, 0x10A7106C, 0x10A71078)):
        p = base + 4096 * i
        put(owner, p)
        cpu.mem_write(p, rows[i])
    for i in range(4):
        p = base + 0x5000 + 4096 * i
        put(items + 0x28 + 4 * i, p)
        cpu.mem_write(p, rows[4 + i])
    cpu.mem_write(0x10371FD0, rows[8])
    # Match the synthetic CPU and fallback strings in the fixture.
    for p, text in ((0x10240704, b"a"), (0x10240714, b"b"), (0x10240724, b"c")):
        cpu.mem_write(p, text + b"\0")
    for i, text in enumerate((b"CPU", b"Title", b"Variant", b"A", b"B")):
        addr = base + 0x16000 + 64 * i
        cpu.mem_write(addr, text + b"\0")
        put(
            0x10284FD0 + 18 * 24 + 4 + 4 * i if i < 3 else 0x101B06E4 + 28 * (i - 3),
            addr,
        )
    put(0x10189720, end + 16)
    put(0x10189718, end + 32)

    def hook(cpu, address, size, _):
        sp = cpu.reg_read(SP)
        pop = result = 0
        if address == 0x1007FFD0:
            # Isolate the already tested common stage reset.
            pass
        elif address == 0x100954F0:
            result = 13
        elif address == 0x10010630:
            # Preallocate the equipment option vector instead of invoking the host heap.
            result = word(sp + 4)
            put(result, base + 0x17100)
            put(result + 12, base + 0x17200)
            put(result + 16, base + 0x17200)
            put(result + 20, base + 0x17300)
            pop = 4
        elif address in (0x1002F337, 0x1002F29A):
            pass
        elif address == end + 16:
            dst, src, n = (word(sp + i) for i in (4, 8, 12))
            if n not in (17, 25, 33):
                raise ValueError("Unexpected text capacity")
            cpu.mem_write(dst, string(src)[:n].ljust(n, b"\0"))
            result = dst
        elif address == end + 32:
            result = int(string(word(sp + 4)) != string(word(sp + 8)))
        elif address == 0x1002F823:
            dst = word(sp + 4)
            text = string(word(sp + 16)) + string(word(sp + 20))
            cpu.mem_write(dst, text + b"\0")
            result = len(text)
        else:
            return
        cpu.reg_write(AX, result)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 4 + pop)

    cpu.hook_add(UC_HOOK_CODE, hook)
    put(stack, end)
    cpu.reg_write(SP, stack)
    cpu.emu_start(0x100BE2D0, end, count=100000)
    if cpu.reg_read(IP) != end:
        raise ValueError("Stage setup did not return")
    players = bytes(cpu.mem_read(stages + 4 + 0x334, 640))
    if players != rows[9]:
        diff = [(i, a, b) for i, (a, b) in enumerate(zip(players, rows[9])) if a != b]
        raise ValueError(
            f"{len(diff)} mismatched player bytes, first offsets {diff[:12]}"
        )
    if bytes(cpu.mem_read(0x10371FD0, 16)) != rows[10]:
        raise ValueError("Random stream mismatch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("module", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    rows = [
        bytes.fromhex(line)
        for line in subprocess.check_output(
            [str(args.executable.resolve()), "--tutorial-players"], text=True
        ).splitlines()
    ]
    if list(map(len, rows)) != [168, 3892, 232, 340, 48, 48, 48, 48, 16, 640, 16]:
        raise ValueError("Invalid fixture")
    compare(pefile.PE(data=raw, fast_load=True).get_memory_mapped_image(), rows)
    print("PASS 640 tutorial player bytes and four final RNG words")


if __name__ == "__main__":
    main()

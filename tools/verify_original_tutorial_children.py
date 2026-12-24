"""Compare the ten mode-six display constructors before virtual initialization.

Run the pinned module offline. Supply zeroed allocations, array iteration
and memset. Skip the process-specific list proxy and sentinel pointers.
"""

import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX,
    UC_X86_REG_ECX,
    UC_X86_REG_ESP,
    UC_X86_REG_EIP,
    UC_X86_REG_ESI,
    UC_X86_REG_EBP,
    UC_X86_REG_EBX,
)
from verify_original_guest import DIGEST


def trace(image):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    base, stack = 0x20000000, 0x203F0000
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    cpu.mem_map(base, 0x400000)
    panel = base + 0x5000
    heap = base + 0x10000
    sizes = {}
    pending = []

    def word(addr):
        return int.from_bytes(cpu.mem_read(addr, 4), "little")

    def put(addr, value):
        cpu.mem_write(addr, struct.pack("<I", value))

    def intercept(u, addr, size, ctx):
        nonlocal heap
        sp = u.reg_read(UC_X86_REG_ESP)

        def finish(pop=0):
            u.reg_write(UC_X86_REG_EIP, word(sp))
            u.reg_write(UC_X86_REG_ESP, sp + 4 + pop)

        if addr == 0x1002F35D:
            n = word(sp + 4)
            sizes[heap] = n
            u.reg_write(UC_X86_REG_EAX, heap)
            heap += n + 16
            finish()
        elif addr == 0x1001D340:
            finish(4)
        elif addr == 0x10033A90:
            u.mem_write(word(sp + 4), bytes([word(sp + 8)]) * word(sp + 12))
            finish()
        elif addr == 0x10030072:
            obj, stride, count, ctor = struct.unpack("<4I", u.mem_read(sp + 4, 16))
            finish(20)
            # Each original thiscall constructor returns through the iterator.
            for j in reversed(range(count)):
                pending.append((obj + stride * j, ctor))
                top = u.reg_read(UC_X86_REG_ESP) - 4
                put(top, u.reg_read(UC_X86_REG_EIP))
                u.reg_write(UC_X86_REG_ESP, top)
                u.reg_write(UC_X86_REG_EIP, base + 4096)
        elif addr == base + 4096:
            obj, ctor = pending.pop()
            u.reg_write(UC_X86_REG_ECX, obj)
            u.reg_write(UC_X86_REG_EIP, ctor)

    cpu.hook_add(UC_HOOK_CODE, intercept)

    def run(start):
        cpu.reg_write(UC_X86_REG_ESP, stack)
        cpu.emu_start(start, 0x101543D1, count=50000)
        if cpu.reg_read(UC_X86_REG_EIP) != 0x101543D1 or pending:
            raise RuntimeError("Incomplete initializer")

    for addr in (0x10184290, 0x10188090):
        put(stack, 0x101543D1)
        run(addr)
    cpu.reg_write(UC_X86_REG_ESI, base)
    cpu.reg_write(UC_X86_REG_EBP, panel)
    cpu.reg_write(UC_X86_REG_EBX, 0)
    put(base + 4, 6)
    run(0x10154051)
    for i in range(10):
        p = word(panel + 0x64 + 4 * i)
        yield list(struct.unpack("<%dI" % (sizes[p] // 4), cpu.mem_read(p, sizes[p])))


if __name__ == "__main__":
    module = Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(module).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    actual = subprocess.check_output(
        [sys.argv[2], "--tutorial-children"], text=True
    ).splitlines()
    if len(actual) != 10:
        raise RuntimeError("Expected ten display children")
    total = 0
    for i, expected in enumerate(
        trace(pefile.PE(data=module, fast_load=True).get_memory_mapped_image())
    ):
        row = list(map(int, actual[i].split()))
        if len(row) != len(expected):
            raise RuntimeError(f"Child {i} size mismatch")
        for j, (a, b) in enumerate(zip(row, expected)):
            if 4 * j in (0x48, 0x5C):
                continue
            if a != b:
                raise RuntimeError(
                    f"Child {i} +{4*j:#x}: native {a:#x}, original {b:#x}"
                )
            total += 1
    print(f"PASS ten tutorial children, {total} words")

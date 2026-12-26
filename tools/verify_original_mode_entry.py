"""Compare mode overlay initialization and 41 pre-input ticks on the pinned DLL.

Intercept heap, AFP layer creation and the audio call. The callback dispatcher,
button disable methods and mode and overlay initializers execute in isolation.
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
    UC_X86_REG_ESI,
    UC_X86_REG_EIP,
    UC_X86_REG_ESP,
)
from verify_original_guest import DIGEST


def trace(module):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(
        0x10000000, pefile.PE(data=module, fast_load=True).get_memory_mapped_image()
    )
    scene = 0x20000000
    cpu.mem_map(scene, 0x20000)
    overlay, layer, render = scene + 4096, scene + 8192, scene + 12288
    stack, end = scene + 0x10000, scene + 0x11000
    buttons = [scene + 0x4000 + i * 512 for i in range(7)]
    cues = []

    def put(address, *values):
        cpu.mem_write(address, struct.pack("<" + "I" * len(values), *values))

    def read(address):
        return int.from_bytes(cpu.mem_read(address, 4), "little")

    def hook(u, address, size, context):
        if address not in (0x10024520, 0x100290F0, 0x100539B0):
            return
        sp = u.reg_read(UC_X86_REG_ESP)
        if address == 0x10024520:
            if read(sp + 4) != 32:
                raise ValueError("Unexpected allocation")
            u.reg_write(UC_X86_REG_EAX, layer)
            pop = 0
        elif address == 0x100290F0:
            if (read(sp + 4), read(sp + 8)) != (22, 1):
                raise ValueError("Unexpected user layer")
            put(layer + 4, 0x10000008)
            pop = 8
        else:
            cues.append((u.reg_read(UC_X86_REG_EAX), read(sp + 4)))
            u.reg_write(UC_X86_REG_EAX, 1)
            pop = 4
        u.reg_write(UC_X86_REG_EIP, read(sp))
        u.reg_write(UC_X86_REG_ESP, sp + 4 + pop)

    cpu.hook_add(UC_HOOK_CODE, hook)

    def call(entry, *args):
        put(stack, end, *args)
        cpu.reg_write(UC_X86_REG_ESP, stack)
        cpu.emu_start(entry, end, count=5000)
        if cpu.reg_read(UC_X86_REG_EIP) != end:
            raise RuntimeError("Incomplete mode trace")

    call(0x1012D6A0, overlay)
    cpu.reg_write(UC_X86_REG_ECX, overlay)
    call(0x1012D560, 22, 0, 0, 0, 0x3F800000)
    put(0x10A57DD8, render)
    put(0x10A57F58, scene + 0x6000)
    put(scene + 0x6060, 0x1028F1BC)
    put(0x12477E84, scene + 0x7000)
    put(0x12477E80, scene + 0xB000)
    put(0x10A71F9C, scene + 0xC000)
    put(scene + 0x48, scene, 0, 0x100BB240)
    put(scene + 0x79, 1)
    for i, button in enumerate(buttons):
        put(scene + 0xFC + i * 4, button)
        put(button, 0x10294414)
        put(button + 12, 1)
    for tick in range(41):
        cpu.reg_write(UC_X86_REG_ESI, scene + 0x48)
        call(0x1000DEC0)
        values = [
            read(scene + 0x7C) - 1,
            read(scene + 0x68),
            read(scene + 0x84),
            read(scene + 0x78) & 255,
        ]
        values += [read(render + off) for off in range(744, 760, 4)]
        values += [len(cues)] + [read(b + 12) & 255 for b in buttons]
        values += [read(overlay + off) for off in range(16, 68, 4)] + [
            read(overlay + 12) & 255
        ]
        yield " ".join(map(str, values))
        if tick < 40:
            put(render + 748, read(render + 748) - read(render + 744))
    if cues != [(92, 0)]:
        raise RuntimeError("Unexpected cue sequence")


if __name__ == "__main__":
    raw = Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    expected = list(trace(raw))
    native = subprocess.check_output(
        [sys.argv[2], "--mode-entry"], text=True
    ).splitlines()
    if len(native) != len(expected):
        raise RuntimeError("Mode tick count mismatch")
    for i, (a, b) in enumerate(zip(native, expected)):
        if a != b:
            raise RuntimeError(f"Mode tick {i} native {a}, original {b}")
    print("PASS 41 mode callbacks, overlay and seven button flags")

"""Compare overlay initialization, entry ticks and local mode dispatch on the pinned DLL.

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


def trace(module, route=None):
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
    returned = []
    events = []
    # In-memory substitutes only for external memset and POS entry points.
    clear, event = scene + 0x12000, scene + 0x12010
    empty_panel = scene + 0x13000

    def put(address, *values):
        cpu.mem_write(address, struct.pack("<" + "I" * len(values), *values))

    def read(address):
        return int.from_bytes(cpu.mem_read(address, 4), "little")

    def hook(u, address, size, context):
        if address not in (
            0x10024520,
            0x100290F0,
            0x100539B0,
            0x100BA880,
            0x100522F0,
            0x10052240,
            0x10068190,
            clear,
            event,
        ):
            return
        sp = u.reg_read(UC_X86_REG_ESP)
        if address == clear:
            cpu.mem_write(read(sp + 4), bytes([read(sp + 8)]) * read(sp + 12))
            pop = 0
        elif address == event:
            events.append(bytes(cpu.mem_read(read(sp + 8), 48)).split(bytes(1))[0])
            pop = 0
        elif address == 0x10068190:
            returned.append(read(sp + 4))
            pop = 4
        elif address in (0x100BA880, 0x100522F0, 0x10052240):
            # Empty collection is verified separately in verify_original_mode_unlocks.
            pop = 0 if address == 0x10052240 else 4
        elif address == 0x10024520:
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
    if route is not None:
        put(0x10189724, clear)
        put(0x10189550, event)
        put(scene, 0x102922A4)
        put(scene + 0x118, overlay)
        put(scene + 0x120, empty_panel)
        put(scene + 0x128, 0xFFFFFFFF, 2, int(route != 1123))
        put(scene + 0x61D4, 1)
        put(scene + 0x6078, 2400)
        put(scene + 0x7000 + 0x3241, 1)
        put(0x10A71078, scene + 0x15000)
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
        if route is None:
            yield " ".join(map(str, values))
        if tick < 40:
            put(render + 748, read(render + 748) - read(render + 744))
    if cues != [(92, 0)]:
        raise RuntimeError("Unexpected cue sequence")
    if route is None:
        return
    slot = {123: 1, 1023: 2}.get(route, 0)
    for tick in range(41, 120):
        if tick == 46 and route == 1223:
            put(scene + 0x6078, 0)
        if tick == 47 and route != 1223:
            put(buttons[slot] + 40, 5)
        cpu.reg_write(UC_X86_REG_ESI, scene + 0x48)
        call(0x1000DEC0)
        values = [
            route,
            tick,
            read(scene + 80),
            read(scene + 104),
            read(scene + 112),
            read(scene + 116),
            read(scene + 124) - 1,
            read(scene + 128) - 1,
            read(scene + 296),
            byte_flag(cpu, scene + 120),
        ]
        values += [byte_flag(cpu, b + 12) for b in buttons] + [read(render + 748)]
        yield " ".join(map(str, values))
        if returned:
            break
    selected = {23: 0, 123: 2, 1023: 3, 1123: 1, 1223: 0}[route]
    if returned != [[8, 7, 10, 9][selected]]:
        raise ValueError(("Bad return scene", route, returned))
    if cues != [(92, 0), (191, 0), ([97, 100, 98, 99][selected], 0)]:
        raise ValueError(("Bad mode cues", route, cues))
    if events != [
        [
            b"/coin/mode_online",
            b"/coin/mode_local",
            b"/coin/mode_reflesia",
            b"/coin/mode_dojo",
        ][selected]
    ]:
        raise ValueError(("Bad mode event", route, events))


def byte_flag(cpu, addr):
    return cpu.mem_read(addr, 1)[0]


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

    expected = [
        line for route in (23, 123, 1023, 1123, 1223) for line in trace(raw, route)
    ]
    native = subprocess.check_output(
        [sys.argv[2], "--mode-choice"], text=True
    ).splitlines()
    if native != expected:
        for i, (a, b) in enumerate(zip(native, expected)):
            if a != b:
                raise ValueError(f"Choice tick {i}: native {a}, original {b}")
        raise ValueError("Choice length mismatch")
    print("PASS", len(expected), "mode selection ticks including timeout")

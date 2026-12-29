"""Check guest exit dispatcher ticks against the supplied local PE.

Host-only offline comparison. The original movie, input, bookkeeping and
sound providers are isolated at their call boundaries. No assets are copied.
"""

import hashlib
from pathlib import Path
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)

from verify_original_guest import DIGEST


def reference(image, skip, timestamps):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    u.mem_map(0x20000000, 0x20000)
    scene, render, menu, account, cabinet, fade, continuation = range(
        0x20001000, 0x20008000, 0x1000
    )
    stack, end = 0x2001E000, 0x2001F000
    duration, reset, returned = end + 16, end + 32, end + 48

    def put(addr, value):
        u.mem_write(addr, struct.pack("<I", value))

    def word(addr):
        return int.from_bytes(u.mem_read(addr, 4), "little")

    for addr, value in (
        (scene, scene + 256),
        (scene + 256 + 44, returned),
        (scene + 72, scene),
        (scene + 80, 0x100BD3C0),
        (scene + 120, 256),
        (scene + 176, scene + 512),
        (scene + 180, 10),
        (0x10A57DD8, render),
        (0x10A57F58, menu),
        (menu + 468, 1),
        (0x10A71F9C, scene + 1024),
        (0x10A7105C, account),
        (account + 136, timestamps[0]),
        (account + 160, timestamps[1]),
        (0x1018952C, duration),
        (0x12477DDC, 0),
        (0x10A71078, cabinet),
        (cabinet + 48, 73),
        (0x10A7109C, continuation),
        (continuation, continuation + 256),
        (continuation + 256 + 40, reset),
        (0x12477E8C, fade),
        (fade, fade),
        (fade + 28, 256),
        (fade + 108, fade + 256),
        (fade + 112, 11),
        (fade + 256 + 4 * 7, fade + 512),
    ):
        put(addr, value)
    for i in (0, 2, 9):
        put(scene + 512 + 4 * i, scene + 1024 + i * 16)

    cleanup = {
        0x1006B150: 0,
        0x10053820: 8,
        0x1006AF80: 0,
        0x10029800: 8,
        0x100297B0: 4,
        0x100539B0: 4,
        0x100616B0: 0,
        0x100522F0: 4,
        0x10052240: 0,
        duration: 0,
        0x10096490: 0,
        0x10096190: 0,
        reset: 0,
        0x10090650: 0,
        0x1006BC80: 0,
        0x10029900: 0,
        0x100299F0: 4,
        0x10029810: 4,
        returned: 4,
    }
    events = []

    def stub(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        value = 1
        if pc == 0x100616B0:
            value = int(skip and word(scene + 124) in (90, 250))
        elif pc == 0x10053820:
            assert (word(sp + 4), word(sp + 8)) == (189, 4)
            events.append("music")
        elif pc == 0x100539B0:
            assert word(sp + 4) == 0
            events.append(cpu.reg_read(AX))
        elif pc == duration:
            assert (word(sp + 4), word(sp + 8)) == (10, timestamps[2])
            events.append("duration")
        elif pc == 0x10096190:
            assert word(sp + 4) == 17
            events.append("mode")
        elif pc == reset:
            assert word(cabinet + 16) == 73
            events.append("continuation")
        elif pc == 0x10090650:
            events.append("session")
        elif pc == 0x1006BC80:
            assert cpu.reg_read(AX) in (18352, 18432, 18512, 18592)
            assert word(sp + 4) == 50
            events.append("voice")
        elif pc == 0x10029900:
            value = word(fade + 32)
        elif pc == 0x100299F0:
            # Zero-based positions in the mounted switch_00 clip.
            name = bytes(u.mem_read(word(sp + 4), 6)).split(b"\0")[0]
            value = {b"cover": 14, b"stop": 15}[name]
        elif pc == returned:
            assert word(sp + 4) == 0 and word(fade + 60) == 7
            events.append("return")
        cpu.reg_write(AX, value)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 4 + cleanup[pc])

    for pc in cleanup:
        u.hook_add(UC_HOOK_CODE, stub, begin=pc, end=pc)

    def dispatch(address, owner):
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(SI, owner)
        u.emu_start(address, end, count=5000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4

    rows = []
    for _ in range(900):
        dispatch(0x1000DEC0, scene + 72)
        dispatch(0x10008D60, fade)
        rows.append(
            [word(scene + k) for k in (80, 104, 112, 116, 124, 128)]
            + [word(scene + 120) & 255]
        )
        if events and events[-1] == "return":
            break
    assert events == [
        "music",
        213,
        "duration",
        "mode",
        "continuation",
        "session",
        "voice",
        194,
        "return",
    ], events
    return rows


def parent_reference(image, retry):
    """Exercise the actual parent selector and history writes around each return."""
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    base = 0x20000000
    u.mem_map(base, 0x10000)
    stack, end, push = base + 0xF000, base + 0xF100, base + 0xF200

    def put(addr, value):
        u.mem_write(addr, struct.pack("<I", value))

    def word(addr):
        return int.from_bytes(u.mem_read(addr, 4), "little")

    put(base, base + 256)
    put(base + 256 + 40, push)
    put(0x10A7105C, base + 512)
    put(0x10A71078, base + 1024)
    put(0x10A71068, base + 1536)
    for address in (0x12477DD1, 0x10A57F52, 0x10A57F64, 0x12477E60, 0x102AEDC8):
        put(address, 0)
    entries, children = [], []

    def record(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        if pc == push:
            children.append(word(sp + 4))
            assert not word(sp + 8) and not word(sp + 12)
        else:
            entries.append(cpu.reg_read(AX))
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + (16 if pc == push else 4))

    for pc in (push, 0x100ED7F0):
        u.hook_add(UC_HOOK_CODE, record, begin=pc, end=pc)
    # Attract, guest and caution return zero. On timeout 100BEC40
    # explicitly requests 4. The next START uses the retained balance.
    retry_args = [4, 0] if retry else []
    for arg in [None, None, None, 0, *retry_args, 0, 0, 8, 0, 0]:
        put(stack, end)
        put(stack + 4, int(arg is not None))
        put(stack + 8, arg or 0)
        u.reg_write(SP, stack)
        u.reg_write(CX, base)
        u.emu_start(0x100ED970, end, count=500)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 12
    assert children == [4, 32, *([4, 32] if retry else []), 22, 23, 8, 31, 4], children
    assert entries == [4, 32, *([4, 4, 32] if retry else []), 22, 23, 8, 8, 31, 4], entries
    assert [word(base + off) for off in (44, 48, 52, 56)] == [4, 4, 31, 3]
    return entries


def main():
    root = Path(sys.argv[1])
    raw = (root / "modules/reflecbeat.dll").read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    for skip in (False, True):
        mode = "--multi-skip" if skip else "--multi"
        output = subprocess.check_output([sys.argv[2], mode, root], text=True)
        def record(name):
            row, = [line for line in output.splitlines() if line.startswith(name + " ")]
            return list(map(int, row.split()[1:]))

        entries = record("parent-trace")
        assert entries == parent_reference(image, retry=not skip)
        timestamps = record("session-clock")
        start, finish, seconds = timestamps
        assert finish > start > 0 and seconds == (finish - start) // 1000
        print(f"PASS original application history {entries} and {seconds}s clock")
        expected = reference(image, skip, timestamps)
        actual = [
            list(map(int, line.split()[1:]))
            for line in output.splitlines()
            if line.startswith("cardout ")
        ]
        assert len(expected) == len(actual), (mode, len(expected), len(actual))
        for tick, (a, b) in enumerate(zip(expected, actual)):
            assert a == b, (mode, tick, a, b)
        print(f"PASS {len(actual)} guest exit callbacks for {mode}")


if __name__ == "__main__":
    main()

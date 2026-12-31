"""Compare scene 65 with the hash-pinned, isolated x86 fixture and synthetic inputs."""

import argparse
import itertools
import json
import os
from pathlib import Path
import struct
import subprocess
import sys


def compare(executable, root):
    if not __debug__:
        raise RuntimeError("Assertions required for the original fixture")
    os.environ["RBIOS_GAME_ROOT"] = str(root)
    sys.dont_write_bytecode = True
    from original_score_fixture import call, digest, put, scratch, u
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX,
        UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP,
    )

    u.mem_map(0, 4096)  # Constructor's FS:[0] exception chain.
    page, font = scratch + 0x5000, scratch + 0x6000
    switches, panel, slots = font + 0x100, font + 0x200, font + 0x300
    put(0x12477E90, font)
    put(0x10A74358, switches)
    put(0x1247901C, panel)
    put(panel + 0xD4, slots)
    allocations, pops, expected, commands = [], [], [], []

    def get(p):
        return struct.unpack("<I", u.mem_read(p, 4))[0]

    def text(p):
        value, terminator, _ = bytes(u.mem_read(p, 32)).partition(b"\0")
        assert terminator
        return value.decode("ascii")

    def hook(pc, callback, pop=0):
        def visit(uc, addr, size, ctx):
            sp = uc.reg_read(SP)
            result = callback(lambda i: get(sp + 4 * i))
            uc.reg_write(AX, result or 0)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, get(sp))

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        allocations.append(a(1))
        assert len(allocations) <= 7
        return page + 256 * (len(allocations) - 1)

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def copy(a):
        name = text(a(3)).encode("ascii")
        assert len(name) < a(2) == 64
        u.mem_write(a(1), name + b"\0")

    def capture_pop(a):
        assert u.reg_read(CX) == page and a(1) == 0
        pops.append(get(page + 52))

    # Only synthetic startup text exists in this fixture. Use the dash path
    # on all four private rows and compare their layout without reading values.
    private = (0x12475890, 0x12475850, 0x124757D0, 0x124757F0)
    for address in private:
        u.mem_write(address, b"-\0")
    for address, value in ((0x12475870, b"ABC:J:A:A:2000010100"),
                           (0x12475830, b"boot-1"), (0x12475810, b"avs-2")):
        u.mem_write(address, value + b"\0")

    def capture_label(a):
        assert get(font + 8) == 0
        rgba = struct.unpack("<4f", u.mem_read(font + 12, 16))
        assert rgba == (1., 1., 1., 1.)
        value = "UNAVAILABLE" if a(3) in private else text(a(3))
        expected.append(f"{a(1)} {a(2)} {get(font + 4)} {get(font)} 4294967295 {value}")

    def unexpected_sprite(a):
        raise AssertionError("SYSTEM INFORMATION drew a button")

    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    hook(0x10076870, capture_label)
    hook(0x1002AC30, unexpected_sprite)
    hook(0x10068190, capture_pop, 4)
    call(0x101856D0)  # Common TEST white.
    call(0x10186B90)  # Scene 65 white.
    assert call(0x100030E0) == page and get(page) == 0x1028D3AC
    assert call(0x1016CE90, [0], ecx=page) & 255
    assert allocations == [128, 20, 180, 180, 180, 180, 180]
    assert not any(u.mem_read(0x12477DCC, 5))
    call(0x1016CCD0, ecx=page)
    assert len(expected) == 17
    initial = bytes(u.mem_read(page, 7 * 256))
    # Exercise all raw switch combinations, repeats, contact edges and claims,
    # including two simultaneous touches where one slot may already be owned.
    touches = [(0, 0, 0), (3, 3, 0), (3, 3, 1)]
    for i in range(15):
        bit = 1 << i
        touches.extend([(bit, 0, 0), (0, bit, 0), (bit, bit, bit), (bit, bit, 0)])
    keys = (0, 0x4000, 0x8000, 0xC000)
    exits = 0
    for (edge, held, repeat), (active, pressed, claimed) in itertools.product(
            itertools.product(keys, repeat=3), touches):
        commands.append(f"{edge} {held} {repeat} {active} {pressed} {claimed}")
        u.mem_write(switches + 8, struct.pack("<3I", edge, held, repeat))
        contacts = bytearray(15 * 64)
        for i in range(15):
            offset, bit = 64 * i, 1 << i
            contacts[offset] = bool(active & bit)
            contacts[offset + 4] = i
            contacts[offset + 32] = bool(pressed & bit)
            contacts[offset + 56] = bool(claimed & bit)
        u.mem_write(slots + 4, bytes(contacts))
        put(0x12479018, 0xFFFFFFFF)
        call(0x1016CC10, [0, 0], ecx=page)
        ticks = get(page + 52)
        expected.append(f"{ticks} {len(pops)} {get(0x12479018)}")
        if pops:
            assert pops == [ticks]
            exits += 1
            pops.clear()
            u.mem_write(page, initial)

    lines = subprocess.check_output(
        [executable, "--batch", root / "modules/reflecbeat.dll"],
        input="\n".join(commands) + "\n", text=True, timeout=30,
    ).splitlines()
    for i, (original, native) in enumerate(zip(expected, lines, strict=True)):
        if original != native:
            case = f"label {i}" if i < 17 else f"input {commands[i - 17]}"
            raise AssertionError(f"{case} original {original!r}, native {native!r}")
    return dict(
        status="passed", game_sha256=digest, labels=17, updates=len(commands), exits=exits,
        functions=["0x100030E0", "0x1016CE90", "0x1016CC10", "0x1016CCD0"],
        limits="Synthetic startup text and cabinet frames. Private values replaced by "
               "UNAVAILABLE. Captured label and pop requests only. No device or renderer.",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--dependencies", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    executable = args.executable.resolve(strict=True)
    if executable.is_relative_to(root) or executable.suffix.lower() == ".dll":
        raise ValueError("Use a native test binary outside the original directory")
    if args.dependencies:
        sys.path.append(str(args.dependencies.resolve(strict=True)))
    if args.report and args.report.resolve().is_relative_to(root):
        raise ValueError("Keep the report outside the original directory")
    report = compare(executable, root)
    if args.report:
        with args.report.open("x", encoding="utf8") as f:
            json.dump(report, f, indent=2)
            f.write("\n")
    print("PASS SYSTEM INFORMATION", report["updates"], "updates,", report["exits"], "exits, 17 labels")


if __name__ == "__main__":
    main()

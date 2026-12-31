"""Compare scene 48 with the pinned, isolated x86 fixture. No game process or transport."""

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import struct
import subprocess
import sys


def compare(executable, root):
    if not __debug__:
        raise RuntimeError("The pinned fixture requires assertions")
    sys.dont_write_bytecode = True
    os.environ["RBIOS_GAME_ROOT"] = str(root)
    import original_score_fixture as f
    from unicorn import UC_HOOK_CODE, UC_PROT_READ, UC_PROT_WRITE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EDX as DX,
        UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP, UC_X86_REG_FPCW,
    )

    u, put, call = f.u, f.put, f.call
    u.mem_map(0, 4096, UC_PROT_READ | UC_PROT_WRITE)  # Constructor SEH slot.
    page, cabinet, font, status = (f.scratch + i * 4096 for i in range(8, 12))
    commands, expected, labels, sprites = [], [], [], []
    counts = Counter()

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def string(p):
        text, nul, _ = bytes(u.mem_read(p, 128)).partition(b"\0")
        assert nul
        return text

    def hook(pc, action, pop=0):
        def visit(uc, address, size, ctx):
            sp = uc.reg_read(SP)
            result = action(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, result or 0)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, word(sp))
        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        assert a(1) == (20, 180, 180, 180, 180, 180, 72)[len(allocations)]
        allocations.append(a(1))
        return page + 256 * len(allocations)

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def copy(a):
        text = string(a(3))
        assert a(2) in (64, 25) and len(text) < a(2)
        u.mem_write(a(1), text + b"\0")

    def format_text(a):
        assert a(1) == 0x10A73710 and a(2) == 3000
        fmt = string(a(3))
        if fmt in (b"%2s", b"%s"):
            text = fmt % string(word(a(4)))
        else:
            assert b"%" not in fmt
            text = fmt
        u.mem_write(a(1), text + b"\0")
        return len(text)

    def label(a):
        assert a(1) == font
        r, g, b, alpha, x, y = struct.unpack("<4f2I", u.mem_read(font + 12, 24))
        color = int(alpha * 255) << 24 | int(r * 255) << 16 | int(g * 255) << 8 | int(b * 255)
        labels.append(struct.pack("<4I", x, y, color, word(font + 4)) + string(0x10A73710) + b"\0")

    def sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append(struct.pack("<3I", a(2), a(3), a(5)) + string(a(1)) + b"\0")

    def save(a):
        nonlocal writes
        assert string(u.reg_read(CX)) == b"net" and u.reg_read(DX) == cabinet + 248 and a(1) == 32
        assert not writes and u.mem_read(cabinet + 248, 32) == u.mem_read(page + 160, 32)
        writes += 1
        counts["save_requests"] += 1
        # The original has already published the record. Decline actual I/O,
        # including its follow-up property write. The scene ignores the result.
        return 0

    def request(a, child):
        nonlocal decision
        assert u.reg_read(CX) == page and not decision
        if child:
            assert a(1) in (49, 50) and not a(2) and not a(3)
            if a(1) == 50:
                assert string(0x10A58000) == string(page + 164)
            decision = a(1)
            counts["child_requests"] += 1
        else:
            assert a(1) == 0
            decision = -1
            counts["pop_requests"] += 1

    def forbidden(a):
        raise AssertionError(f"Unexpected external operation at {u.reg_read(IP):08x}")

    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    hook(0x100DCD80, lambda a: u.mem_write(0x12477D3C, struct.pack("<3I", *masks)))
    hook(0x1002F9B6, format_text)
    hook(0x10076060, label, 4)
    hook(0x1002AC30, sprite, 24)
    hook(0x100954F0, lambda a: area)
    hook(0x10064760, save)
    hook(0x10068250, lambda a: request(a, True), 12)
    hook(0x10068190, lambda a: request(a, False), 4)
    for pc in (0x10091F50, 0x100B0060, 0x100AFFF0):
        hook(pc, forbidden)
    put(0x10A71078, cabinet)
    put(0x12477E90, font)
    put(0x12477E60, status)
    put(status + 4, 5)  # Offline arm of 100DCAE0.
    u.reg_write(UC_X86_REG_FPCW, 0x27F)
    for pc in (0x101856A0, 0x101856D0, 0x101866D0, 0x10186750, 0x10186780, 0x101867B0, 0x101867E0):
        call(pc)
    allocations = []
    callback = writes = decision = area = 0
    masks = (0, 0, 0)

    def reset(setting=3, enabled=1, region=0):
        nonlocal area, callback, writes
        commands.append(f"reset {setting} {enabled} {region}")
        counts["scenes"] += 1
        area, writes = region, 0
        allocations.clear()
        u.mem_write(page, bytes(4096))
        put(0x102AEDC8, setting)
        for p, state in ((0x10372450, 0), (0x10372470, 0), (0x10372490, 2)):
            put(p, state)
        raw = struct.pack("<I25s3B", enabled, b"ARCADE", 0xAA, 0, 0xBB)
        u.mem_write(cabinet + 248, raw)
        assert call(0x100D40C0, eax=page) == page and word(page) == 0x10291304
        assert call(0x100D4150, (0,), ecx=page) & 255
        callback = word(page + 192)
        assert len(allocations) == 7 and word(callback) == page
        assert word(callback + 8) == 0x100D3DA0 and u.mem_read(page + 128, 64) == raw * 2

    def step(pressed=0, repeat=None, resume=0):
        nonlocal masks, decision
        if repeat is None:
            repeat = pressed
        masks = pressed, pressed | repeat, repeat
        commands.append(f"step {pressed} {repeat} {resume}")
        if resume == 2:
            u.mem_write(0x10A58000, b"NEW\0")
        decision = 0
        labels.clear()
        sprites.clear()
        call(0x100D4030, (int(bool(resume)), 0), ecx=page)
        fields = [word(page + i) for i in (52, 196, 92, 96)]
        fields.extend(word(callback + i) for i in (8, 16, 32, 40, 44, 52, 56))
        fields.extend((u.mem_read(callback + 48, 1)[0], writes, decision))
        raw = u.mem_read(page + 128, 64) + u.mem_read(cabinet + 248, 32)
        call(0x100D4310, ecx=page)
        assert labels and len(sprites) == 3
        counts["labels"] += len(labels)
        counts["sprites"] += len(sprites)
        counts["snapshots"] += 1
        where = f"scene {counts['scenes']} frame {fields[0]} ({commands[-1]})"
        reboot = (word(callback + 8), word(callback + 40)) in (
            (0x100D4730, 6), (0x100D4410, 8),
        )
        if reboot:
            assert labels[0].endswith(b"PLEASE TURN OFF THE SWITCH AND REBOOT.\0")
            counts["reboot_notices"] += 1
        expected.append((where, [*map(str, fields), raw.hex(), b"".join(labels + sprites).hex()], reboot))
        return decision

    up, down, left, right, enter, service, test = 1, 2, 4, 8, 16, 32, 64
    for setting in range(4):
        reset(setting, 0, (55, 49, 54, 13)[setting])
        step()
        for key in (up, down, test):
            for _ in range(6):
                step(0, key)
    for index in range(56):
        reset(region=index)
        step()
    reset()
    step(0, service)
    step(service)
    step(service)
    assert step(service, down) == 50
    step(resume=2)
    assert step(enter, test) == 49
    step(resume=1)
    step(down)
    step(enter)  # Factory settings
    step(down)
    step(service)
    step()
    step()
    for _ in range(121):
        step(0, down)
    assert step() == -1 and writes == 1

    # Explicit save also writes an unchanged record. A forced ON value is
    # unchanged for the reboot comparison even when factory reset edits +160.
    for setting, enabled in ((3, 1), (1, 0)):
        reset(setting, enabled)
        step(up)
        step(up)
        if setting == 1:
            step(up)
            step(enter)
            step(down)
        step(enter)
        step()
        step()
        for _ in range(121):
            step()
        assert step() == -1 and writes == 1

    # Only the shop name changed. YES writes and pops without a reboot.
    reset()
    step(down)
    assert step(enter) == 50
    step(resume=2)
    step(up)
    step(up)
    step(enter)
    step()
    step(left)
    step(service)
    step()
    for _ in range(121):
        step()
    assert step() == -1 and writes == 1

    reset()
    step(up)
    step(service)
    step()
    assert step() == -1 and not writes
    for direct, discard in ((False, True), (False, False), (True, False)):
        reset()
        step(enter)
        step(up)
        if direct:
            step(up)
        step(enter)
        step()
        if not direct:
            assert word(page + 92) == word(page + 96) == 1
            if not discard:
                step(right)
                step(left)
                step(enter, test)
            step(service)
        if not discard:
            step()
        for tick in range(121):
            assert not step(0, test)
            assert word(callback + 56) == tick + 1
        if discard:
            assert step() == -1 and not writes
        else:
            assert writes == 1 and word(callback + 44) == (6 if direct else 8)
            assert not step()

    output = subprocess.check_output(
        [executable, "--batch", root / "modules/reflecbeat.dll"],
        input="\n".join(commands) + "\n", text=True, timeout=30,
    ).splitlines()
    assert len(output) == len(expected), (len(output), len(expected))
    names = ("frames row prompt no handler previous queued step next ticks stepTicks "
             "pending writes request records draw").split()
    for (where, original, reboot), line in zip(expected, output, strict=True):
        fields = line.split()
        if reboot:
            # Verify the host-only hint separately and compare all original
            # draw records, including the power-cycle message, byte for byte.
            hint = (struct.pack("<4I", 384, 1172, 0xFFFFFFFF, 1)
                    + b"ENTER, TEST OR SERVICE = RETURN\0").hex()
            assert fields[-1].count(hint) == 1, where
            fields[-1] = fields[-1].replace(hint, "")
        for key, ref, native in zip(names, original, fields, strict=True):
            if ref != native:
                start = next((i for i, pair in enumerate(zip(ref, native)) if pair[0] != pair[1]),
                             min(len(ref), len(native)))
                raise AssertionError(f"{where} {key} offset {start}: "
                                     f"x86 {ref[start:start+64]}, native {native[start:start+64]}")
    return dict(game_sha256=f.digest, **counts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--dependencies", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    executable = args.executable.resolve(strict=True)
    if executable.is_relative_to(root) or executable.name.lower() not in (
        "rboriginaltestnetwork.exe", "rboriginaltestnetwork",
    ):
        raise ValueError("Use the native scene 48 test executable outside the game directory")
    if args.dependencies:
        sys.path.insert(1, str(args.dependencies.resolve(strict=True)))
    if args.report and args.report.resolve().is_relative_to(root):
        raise ValueError("Write the comparison report outside the game directory")
    result = dict(status="passed", **compare(executable, root),
                  limits="Offline scene 48 with injected merged masks and area index. "
                         "Captures child, pop and save requests only. No external I/O, "
                         "child execution, pixels or native reboot acknowledgement compared.")
    if args.report:
        with args.report.open("x", encoding="utf8") as report:
            json.dump(result, report, indent=2)
            report.write("\n")
    print("PASS original TEST network options", result)


if __name__ == "__main__":
    main()

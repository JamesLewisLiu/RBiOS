"""Compare TEST BOOKKEEPING (51) with isolated x86 and an entirely synthetic bank."""

import argparse
import hashlib
from itertools import zip_longest
import json
import os
from pathlib import Path
import struct
import subprocess
import sys


AVS = "d062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91"
UP, DOWN, LEFT, RIGHT, ENTER, SERVICE, TEST = 1, 2, 4, 8, 16, 32, 64
PAGES = (0x100DB840, 0x100DB700, 0x100DB5D0, 0x100DB4A0, 0x100DC4B0)
MISSING = 0xFFFFFFFF
# Scene words shared with the batch reader. Both embedded dispatchers include
# the previous, staged and pending callbacks, step flags and two tick counts.
CALLBACK = (8, 16, 24, 32, 40, 44, 48, 52, 56)
OFFSETS = (52, 72, 76, 84, 88, 92, 96, 100, 104,
           *(128 + i for i in CALLBACK), *(200 + i for i in CALLBACK), 708, 712, 716)


def compare_sample(index, command, original, native):
    if original == native:
        return
    context = f"Sample {index} ({command[:40]})"
    state, *output = original.split("|")
    actual, *other = native.split("|")
    names = ["exit", "timer", *(f"scene+{i}" for i in OFFSETS)]
    if command.startswith("D "):
        names.extend(f"scene+{i}" for i in range(272, 708, 4))
    for name, a, b in zip_longest(names, state.split(), actual.split()):
        if a != b:
            raise AssertionError(f"{context} {name} original {a}, native {b}")
    for i, (a, b) in enumerate(zip_longest(output, other)):
        if a != b:
            raise AssertionError(f"{context} output {i} original {a!r}, native {b!r}")
    raise AssertionError(f"{context} unexpected state formatting")


def compare(root, executable):
    if not __debug__:
        raise RuntimeError("The pinned instruction fixture requires assertions")
    sys.dont_write_bytecode = True
    os.environ["RBIOS_GAME_ROOT"] = str(root)
    from original_score_fixture import call, digest, end, pefile, put, scratch, u
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EDX as DX,
        UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP,
    )

    # AVS 255 is the same self-contained calendar conversion used by TEST CLOCK.
    avs = (root / "modules/libavs-win32.dll").read_bytes()
    if hashlib.sha256(avs).hexdigest() != AVS:
        raise ValueError("Unexpected AVS revision")
    u.mem_write(end + 0x1000, pefile.PE(data=avs).get_data(0x19A10, 0x118))
    put(0x101896F0, end + 0x1000)
    put(0x10189708, end + 0x2000)
    put(0x1018952C, end + 0x2100)
    u.mem_map(0, 4096)  # Factory exception chain.
    scene, cabinet, font = scratch + 0x5000, scratch + 0x6000, scratch + 0x7000
    switches, panel, slots = font + 0x100, font + 0x200, font + 0x400
    put(0x10A71078, cabinet)
    put(0x12477E90, font)
    put(0x10A74358, switches)
    put(0x1247901C, panel)
    put(panel + 0xD4, slots)
    expected, commands, events, labels, sprites = [], [], [], [], []
    allocations, freed, pops = [], [], []
    counts = dict(resets=0, updates=0, draws=0, labels=0, sprites=0, exits=0,
                  queries=0, fixture_writes=0, wall_samples=0, elapsed_samples=0)

    def read(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def field(offset):
        return read(scene + offset)

    def string(p):
        text, sep, _ = bytes(u.mem_read(p, 128)).partition(b"\0")
        assert sep
        return text

    def hook(pc, callback, pop=0):
        def visit(uc, addr, size, ctx):
            sp = uc.reg_read(SP)
            result = callback(lambda i: read(sp + 4 * i))
            uc.reg_write(AX, (result or 0) & 0xFFFFFFFF)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, read(sp))

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        allocations.append(a(1))
        assert len(allocations) <= 7
        return scene if len(allocations) == 1 else scene + 0x300 + 256 * (len(allocations) - 2)

    def clear(a):
        assert not a(2) and a(3) in (64, 92, 208, 256)
        u.mem_write(a(1), bytes(a(3)))
        return a(1)

    def copy(a):
        text = string(a(3))
        assert len(text) < a(2) == 64
        u.mem_write(a(1), text + b"\0")

    def milliseconds(a):
        assert a(1) in (0, 1)
        value = elapsed if a(1) else now
        events.append(f"T {a(1)}")
        counts["elapsed_samples" if a(1) else "wall_samples"] += 1
        u.reg_write(DX, value >> 32)
        return value

    def bank(a):
        code = a(1)
        x = a(2) if code in (2, 6, 8, 9, 11, 12) else 0
        y = a(3) if code in (2, 6, 8, 9, 12) else 0
        if code in (2, 4, 5, 12):
            assert allow_writes
            if code == 12:
                assert x == 2
                variables[4] = y
            else:
                assert x <= 1 and not y
            events.append(f"W {code} {x} {y}")
            counts["fixture_writes"] += 1
            return
        events.append(f"Q {code} {x} {y}")
        counts["queries"] += 1
        if code == 3:
            return enabled
        if code in (6, 8):
            assert x == 0 and y < 4
            if code == 6:
                u.mem_write(a(4), struct.pack(f"<{len(series[y])}I", *series[y]))
            else:
                put(a(4), totals[y][0])
                put(a(5), totals[y][1])
        elif code == 9:
            assert x in (1, 2, 3) and not y
            return times[x]
        elif code == 11:
            return variables[x]
        else:
            raise AssertionError(f"Unexpected EA3 command {code}")

    def format_date(a):
        fmt = string(a(3))
        assert a(2) == 256 and fmt == b"%04d-%02d-%02d(%s)"
        text = fmt % (a(4), a(5), a(6), string(a(7)))
        u.mem_write(a(1), text + b"\0")
        return len(text)

    def format_label(a):
        assert a(1) == 0x10A73710 and a(2) == 3000
        text = string(a(3))
        if b"%" in text:
            assert text in (b"%5d", b"-%02d:", b"%02d:00", b"%4dH%02dM%02dS",
                            b"%02dM%02dS", b"%02d:%02d:%02d")
            n = text.count(b"%")
            text %= struct.unpack(f"<{n}i", u.mem_read(a(4), n * 4))
        u.mem_write(a(1), text + b"\0")
        return len(text)

    def label(a):
        assert a(1) == font and read(font) == 2 and not read(font + 8)
        r, g, b, alpha, x, y = struct.unpack("<4f2I", u.mem_read(font + 12, 24))
        color = int.from_bytes(bytes(int(v * 255) for v in (alpha, r, g, b)), "big")
        labels.append(f"{x} {y} {color} {read(font + 4)} " + string(0x10A73710).decode("ascii"))

    def sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append(f"{a(2)} {a(3)} {a(5)} " + string(a(1)).decode("ascii"))

    def pop(a):
        assert not pops and u.reg_read(CX) == scene and not a(1)
        pops.append(field(52))
        counts["exits"] += 1

    hook(0x1002F35D, allocate)
    hook(0x1002F337, lambda a: freed.append(a(1)))
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    hook(0x1002F823, format_date)
    hook(0x1002F9B6, format_label)
    hook(0x10076060, label, 4)
    hook(0x1002AC30, sprite, 24)
    hook(0x10068190, pop, 4)
    hook(end + 0x2000, milliseconds)
    hook(end + 0x2100, bank)
    # Common colors, original menu and page callback tables, local green/white/red.
    for pc in (0x101856A0, 0x101856D0, 0x10185700, 0x101857A0,
               0x10185800, 0x10185830, 0x10185860):
        call(pc)
    assert tuple(read(0x10372168 + 16 * i) for i in range(5)) == PAGES

    def capture(command):
        assert field(128) == field(200) == scene
        assert u.mem_read(cabinet, 340) == record
        state = [int(bool(pops)), read(0x12478EEC), *map(field, OFFSETS)]
        if command.startswith("D "):
            # Include cached words that are skipped by the display, e.g. this week.
            state.extend(struct.unpack("<109I", u.mem_read(scene + 272, 436)))
        commands.append(command)
        expected.append("|".join([" ".join(map(str, state)), *events, *labels, *sprites]))
        counts["labels"] += len(labels)
        counts["sprites"] += len(sprites)
        events.clear()
        labels.clear()
        sprites.clear()

    def finish():
        buttons = [field(108 + 4 * i) for i in range(5)]
        call(0x100DB3B0, ecx=scene)
        assert freed == buttons and not any(u.mem_read(scene + 108, 20))
        capture("X")

    def reset(on, clock=1, offset=0, region=0, empty=False, writable=False):
        nonlocal enabled, record, series, totals, times, variables, allow_writes
        if counts["resets"]:
            finish()
        counts["resets"] += 1
        allocations.clear()
        freed.clear()
        pops.clear()
        enabled, allow_writes = on, writable
        record = bytearray([0xA5] * 340)
        struct.pack_into("<B3xi", record, 52, clock, offset)
        u.mem_write(cabinet, bytes(record))
        put(0x12478EEC, 0)
        put(0x12478FF0, region)
        u.mem_write(scene, bytes(4096))
        series, totals = [], []
        for period, length in enumerate((8, 53, 7, 24)):
            values = [MISSING if empty or i % 5 == 2 else 100 * period + i for i in range(length)]
            if not empty:
                values[3] = 0xFFFFFFFE  # Signed %5d. Only -1 produces a red dash.
                values[-1] = 123456 + period
            series.append(values)
            totals.append([MISSING, MISSING] if empty else [50000 + period, 700 + period])
        times = [0, 3671, 59, 3662] if not empty else [0] * 4
        variables = dict(zip((1, 2, 4, 8), (3, 2, 90061, 7) if not empty else (0,) * 4))
        data = [on, clock, offset, region, int(writable), *times, *variables.values()]
        for total, row in zip(totals, series):
            data.extend((*total, *row))
        assert call(0x10002910) == scene and field(0) == 0x10290C6C
        assert call(0x100DC970, (0,), ecx=scene) & 255
        assert allocations == [720, 20] + [180] * 5 and events == ["Q 3 0 0"]
        assert field(136) == (0x100DC210 if on else 0x100DBD90)
        assert field(208) == (PAGES[0] if on else 0x100DBBC0)
        capture("R " + " ".join(map(str, data)))

    def update(key=0, *, held=None, repeat=None, contact=0, resume=False):
        assert not pops
        held = key if held is None else held
        repeat = key if repeat is None else repeat
        # Inject the three button samples before 100DCD80. Leave its priority
        # chains, actual enabled bits, common prompt pass and timer intact.
        for i in range(5):
            button = field(108 + 4 * i)
            active = u.mem_read(button + 12, 1)[0]
            assert active == u.mem_read(button + 44, 1)[0]
            data = bytes(active and bool(mask & 1 << i) for mask in (held, key, repeat))
            u.mem_write(button + 92, data)
        for i, mask in enumerate((key, held, repeat)):
            put(switches + 8 + 4 * i, ((mask & SERVICE) << 10) | ((mask & TEST) << 8))
        # Last panel slot, away from the five logical buttons.
        slot = slots + 4 + 14 * 64
        for offset, bit in ((0, 1), (32, 2), (56, 4)):
            u.mem_write(slot + offset, bytes([bool(contact & bit)]))
        tick = field(52)
        call(0x100DC070, (0, int(resume)), ecx=scene)
        assert field(52) == tick + 1 and (not pops or pops == [tick + 1])
        counts["updates"] += 1
        capture(f"U {key} {held} {repeat} {contact} {int(resume)}")

    def draw(active_ms=0):
        nonlocal elapsed
        elapsed = active_ms
        call(0x100DC6E0, ecx=scene)
        assert labels[0] == "384 16 4294967295 1 BOOKKEEPING"
        counts["draws"] += 1
        capture(f"D {now} {elapsed}")

    def step(key=0, **kw):
        update(key, **kw)
        draw()

    def wait_for_notice(code):
        # 100DBD90 / 100DC350 test the step age before 1000DEC0 increments it.
        for age in range(1, 122):
            update()
            assert field(168) == code and field(184) == age
            if age in (1, 120, 121):
                draw()
            if age <= 120:
                assert not pops and not field(160)

    enabled = allow_writes = record = series = totals = times = variables = None
    now, elapsed = 951782399999, 0
    reset(1)
    step()
    assert "|490 88 4294967295 2   700|" in expected[-1]
    assert "|490 160 4294901760 2 -|" in expected[-1]
    assert "|490 178 4294967295 2    -2|" in expected[-1]
    draw()
    assert "|Q " not in expected[-1]
    for i in (1, 2, 3, 4, 0):
        step(RIGHT)
        assert field(712) == i and field(208) == PAGES[i - 1] and field(232) == PAGES[i]
        draw()
        assert field(208) == PAGES[i] and field(256) == 1
        if i == 1:
            assert "|313 70 4294967295 2   101|" in expected[-1]
            assert "|526 520 4294967295 2 123457|" in expected[-1]
        elif i == 2:
            assert "|313 196 4294967295 0 SUNDAY|455 196 4294967295 2 123458|" in expected[-1]
        elif i == 3:
            assert "|313 502 4294967295 0 23:00|455 502 4294967295 2 123459|" in expected[-1]
        elif i == 4:
            assert "|526 124 4294967295 2 12M14S|" in expected[-1]
            assert "|526 268 4294967295 2 2000-02-28(Mon)|" in expected[-1]
    # Delayed draws, simultaneous masks and repeated TEST versus a fresh edge.
    update(LEFT | RIGHT, resume=True)
    update(TEST | LEFT)
    draw()
    assert field(712) == 0 and field(232) == PAGES[0]
    step(0, held=TEST, repeat=TEST)
    assert field(712) == 0
    step(0, held=LEFT, repeat=LEFT)
    assert field(712) == 4
    step(ENTER | RIGHT | SERVICE)
    assert not pops and field(712) == 0
    step(SERVICE)
    assert pops

    # Read-only draws above keep clock 1 at zero. Separately exercise the
    # original elapsed-time update against an explicitly mutable memory cell.
    reset(1, writable=True)
    draw()
    step(LEFT)
    draw(42765)
    assert read(0x12478EEC) == 42 and variables[4] == 90061
    draw(48999)
    assert read(0x12478EEC) == 48 and variables[4] == 90067
    assert "|W 12 2 90067|" in expected[-1] and "|526 70 4294967295 2   25H01M07S|" in expected[-1]

    for region, clock, offset in ((0, 1, 0), (1, 0, -1), (2, 1, 32400), (3, 1, -43200)):
        reset(1, clock, offset, region, empty=True)
        step()
        for key in (TEST, RIGHT, RIGHT, RIGHT):
            step(key)
            draw()
        assert field(208) == PAGES[4]
        assert ("TOTAL FREE FIRST PLAY COUNT" in expected[-1]) == (region != 2)
        assert ("CLOCK NOT SET" in expected[-1]) == (not clock)
        for now in (0, 999, 1000, 951782400000, 4107542400000, 4294967295999, 4294967296000):
            draw()
        step(ENTER)
        assert pops

    # A fresh SERVICE edge with TEST already held switches to the submenu.
    # EXIT with unchanged enabled state first returns to the seven-day page.
    reset(1)
    step(TEST)
    step(SERVICE, held=TEST | SERVICE)
    assert field(160) == 0x100DBD90 and field(232) == 0x100DBBC0
    step()
    assert "|460 70 4294901760 0 ON|" in expected[-1]
    for key in (UP, ENTER, 0, 0):
        step(key)
    assert not pops and field(136) == 0x100DC210 and field(208) == PAGES[0]
    step(SERVICE)
    assert pops

    reset(0)
    step(UP)  # Initial mask is still the pages mask until the first update.
    assert not field(708) and "|460 70 4278255360 0 OFF|" in expected[-1]
    for key, row in ((DOWN, 1), (DOWN, 3), (UP, 1), (UP, 0), (UP, 4), (TEST, 0)):
        step(key)
        assert field(708) == row
    step(0, held=TEST, repeat=TEST)
    step(UP)
    step(UP)
    step(ENTER)
    assert not pops and field(172) == 5
    step()
    assert pops

    for dismiss in ("touch", "service"):
        reset(0, clock=0)
        step(RIGHT)
        assert field(172) == 3 and not field(168)
        for contact in (0, 1, 2, 7):
            step(ENTER, contact=contact)
            assert field(168) == 3 and not (field(176) & 1)
        if dismiss == "touch":
            step(contact=3)
        else:
            step(SERVICE)
        assert field(176) & 1
        step()
        assert not field(168) and not field(716)

    # Capture only the original commands in the explicitly writable cases.
    # The bank has no storage, and no EA3 library or save path is invoked.
    for change, confirm in ((False, None), (True, False), (True, True)):
        reset(0, writable=confirm is True)
        step()
        if change:
            step(LEFT)
        if confirm is None:
            for key in (DOWN, DOWN, ENTER):
                step(key)
        else:
            for key in (UP, SERVICE, 0):
                step(key)
            assert field(92) == field(96) == 1
            if confirm:
                step(TEST)
            step(ENTER)
        before = counts["fixture_writes"]
        wait_for_notice(2 if confirm is False else 1)
        assert pops and counts["fixture_writes"] - before == (3 if confirm else 0)

    for answers in ((False,), (True, False), (True, True)):
        reset(0, writable=all(answers))
        for key in (0, DOWN, ENTER):
            step(key)
        for yes in answers:
            step()
            assert field(92) == field(96) == 1
            if yes:
                step(RIGHT)
            step(SERVICE)
        before = counts["fixture_writes"]
        wait_for_notice(2 if all(answers) else 3)
        assert not pops and counts["fixture_writes"] - before == (2 if all(answers) else 0)
        assert field(160) == 0x100DBD90 and field(232) == 0x100DBBC0
        step()
        assert field(708) == 0 and field(136) == 0x100DBD90 and field(208) == 0x100DBBC0
    finish()

    if executable:
        native = subprocess.check_output(
            [executable, "--batch", root / "modules/reflecbeat.dll"],
            input="\n".join(commands) + "\n", text=True, timeout=30,
        ).splitlines()
        if len(native) != len(expected):
            raise AssertionError(f"Expected {len(expected)} samples, received {len(native)}")
        for i, (command, original, actual) in enumerate(zip(commands, expected, native), 1):
            compare_sample(i, command, original, actual)
    return dict(status="passed" if executable else "original-only", game_sha256=digest,
                avs_sha256=AVS, **counts,
                functions=["0x10002910", "0x100DC700", "0x100DC970", "0x100DC070",
                           "0x100DC6E0", "0x100DB3B0", "0x1000DEC0", "0x100DCD80",
                           "0x100DC210", "0x100DBD90", "0x100DBBC0", "0x100DC350",
                           "0x100DBAD0", *(f"0x{pc:08X}" for pc in PAGES)],
                limits="Synthetic EA3 replies, cabinet, both clocks and button samples. "
                       "Captured labels, sprites, pops and fixture-only "
                       "write requests. No backing files, renderer or game process.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--executable", type=Path)
    mode.add_argument("--original-only", action="store_true")
    parser.add_argument("--dependencies", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    exe = args.executable.resolve(strict=True) if args.executable else None
    if exe and (exe.is_relative_to(root) or not exe.is_file() or exe.suffix.lower() == ".dll"):
        raise ValueError("Use a native test executable outside the original directory")
    if args.report and args.report.resolve().is_relative_to(root):
        raise ValueError("Keep the report outside the original directory")
    if args.dependencies:
        sys.path.append(str(args.dependencies.resolve(strict=True)))
    report = compare(root, exe)
    if args.report:
        with args.report.open("x", encoding="utf8") as f:
            json.dump(report, f, indent=2)
            f.write("\n")
    print("BOOKKEEPING", report["status"], report["updates"], "updates,",
          report["draws"], "draws,", report["labels"], "labels,", report["exits"], "exits")


if __name__ == "__main__":
    main()

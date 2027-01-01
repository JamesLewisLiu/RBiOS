"""Compare scene 50 and its return to scene 48 with isolated MBR x86 code."""

import argparse
from collections import Counter, namedtuple
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

UP, DOWN, LEFT, RIGHT, ENTER, SERVICE, TEST = 1, 2, 4, 8, 16, 32, 64
SELECT, PICK, WARN = 0x100D3400, 0x100D3650, 0x100D3370
NAME = 0x10A58000
Snapshot = namedtuple(
    "Snapshot",
    "frame title subtitle thirdTitle help field88 prompt answer field100 field104 "
    "slot column row x y scroll handler previous queued step pending ticks stepTicks "
    "flag enabled pop name choices parent",
)


def reference(root):
    """Run only the pinned in-memory fixture, including both sides of the name copy."""
    if not __debug__:
        raise RuntimeError("The pinned fixture requires assertions")
    sys.dont_write_bytecode = True
    os.environ["RBIOS_GAME_ROOT"] = str(root)
    if __package__:
        from . import original_score_fixture as f
    else:
        import original_score_fixture as f
    from unicorn import UC_HOOK_CODE, UC_PROT_READ, UC_PROT_WRITE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EIP as IP,
        UC_X86_REG_ESP as SP, UC_X86_REG_FPCW,
    )

    assert f.GAME_ROOT == root
    u, put = f.u, f.put
    u.mem_map(0, 4096, UC_PROT_READ | UC_PROT_WRITE)  # Factory SEH slot.
    page, parent, cabinet, font = (f.scratch + 4096 * i for i in range(8, 12))
    commands, expected, labels, sprites = [], [], [], []
    allocations, freed = [], []
    counts = Counter()
    case = "initializers"
    masks = (0, 0, 0)
    request = 0

    def words(p, n):
        return struct.unpack(f"<{n}I", u.mem_read(p, 4 * n))

    def word(p):
        return words(p, 1)[0]

    def string(p, limit=128):
        text, nul, _ = bytes(u.mem_read(p, limit)).partition(b"\0")
        assert nul, (case, hex(p))
        return text

    def call(pc, *args, eax=0, ecx=0):
        # A single draw of the 402-cell page exceeds f.call's 10k instruction limit.
        sp = f.stack + 60000
        u.mem_write(sp, struct.pack(f"<{1 + len(args)}I", f.end, *args))
        u.reg_write(SP, sp)
        u.reg_write(AX, eax)
        u.reg_write(CX, ecx)
        try:
            u.emu_start(pc, f.end, count=100000)
        except Exception as exc:
            raise RuntimeError(f"{case} {pc:08x} stopped at {u.reg_read(IP):08x}") from exc
        assert u.reg_read(IP) == f.end and u.reg_read(SP) == sp + 4 * (1 + len(args)), hex(pc)
        return u.reg_read(AX)

    def hook(pc, action, pop=0):
        def visit(uc, address, size, ctx):
            sp = uc.reg_read(SP)
            result = action(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, result or 0)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, word(sp))

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        # Parent controls and callback, child factory, child controls and callback.
        sizes = (20, 180, 180, 180, 180, 180, 72)
        i = len(allocations)
        assert a(1) == (sizes + (1000,) + sizes)[i]
        if i < 7:
            address = parent + 256 * (i + 1)
        elif i == 7:
            address = page
        else:
            address = page + 1024 + 256 * (i - 8)
        allocations.append(address)
        return address

    def release(a):
        assert a(1) in allocations and a(1) not in freed
        freed.append(a(1))

    def clear(a):
        assert not a(2) and (a(3) == 64 or (a(1), a(3)) == (page + 152, 841))
        u.mem_write(a(1), bytes(a(3)))
        return a(1)

    def copy(a):
        assert a(2) in (25, 64)
        text = string(a(3), a(2))
        if a(2) == 25:
            assert (a(1), a(3)) in ((NAME, parent + 164), (parent + 164, NAME))
        u.mem_write(a(1), text + b"\0")

    def label(a):
        # 10076870 receives the original two-byte cells, including empty slots.
        style, center, flags, r, g, b, alpha = struct.unpack("<3I4f", u.mem_read(font, 28))
        assert style == 2 and center in (0, 1) and not flags
        color = int(alpha * 255) << 24 | int(r * 255) << 16 | int(g * 255) << 8 | int(b * 255)
        fmt = string(a(3))
        if fmt in (b"%s", b"%2s"):
            text = fmt % string(a(4))
        else:
            assert b"%" not in fmt
            text = fmt
        labels.append((a(1), a(2), color, center, text))

    def sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append((a(2), a(3), a(5), string(a(1))))

    def push(a):
        nonlocal request
        assert not request and u.reg_read(CX) == parent and (a(1), a(2), a(3)) == (50, 0, 0)
        request = a(1)

    def pop(a):
        nonlocal request
        assert not request and u.reg_read(CX) == page and not a(1) and word(page + 136) == 14
        assert string(NAME, 25)
        request = -1

    def forbidden(a):
        raise AssertionError(f"Unexpected external call at {u.reg_read(IP):08x}")

    hook(0x1002F35D, allocate)
    hook(0x1002F337, release)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    hook(0x100DCD80, lambda a: u.mem_write(0x12477D3C, struct.pack("<3I", *masks)))
    hook(0x10076870, label)
    hook(0x1002AC30, sprite, 24)
    hook(0x10068250, push, 12)
    hook(0x10068190, pop, 4)
    hook(0x100954F0, lambda a: 0)  # Fixed local area index for the resumed parent draw.
    for pc in (0x10064760, 0x10091F50, 0x100B0060, 0x100AFFF0, 0x100DD910, 0x100DD8A0):
        hook(pc, forbidden)
    assert words(0x1036C690, 3) == (50, 4, 0x10003070)
    assert words(0x10291484 + 52, 4) == (0x100D3A70, 0x100D2F50, 0x100D3620, 0x100D39F0)
    put(0x10A71078, cabinet)
    put(0x12477E90, font)
    put(0x102AEDC8, 3)
    u.reg_write(UC_X86_REG_FPCW, 0x27F)
    # Shared colors, parent menu and colors, then scene 50 selected and normal colors.
    for pc in (0x101856A0, 0x101856D0, 0x101866D0, 0x10186750, 0x10186780, 0x101867B0,
               0x101867E0, 0x10186940, 0x10186970):
        call(pc)

    def reset(description, name=b""):
        nonlocal case, masks, request, opening, callback
        case = description
        assert len(name) <= 24 and b"\0" not in name
        initial = name.ljust(25, b"\0")
        opening = struct.pack("<I25s3B", 1, initial, 0xAA, 0, 0xBB)
        commands.append(f"reset {initial.hex()}")
        counts["scenes"] += 1
        allocations.clear()
        freed.clear()
        u.mem_write(page, bytes(8192))
        u.mem_write(font, bytes(28))
        u.mem_write(cabinet + 248, opening)
        u.mem_write(NAME, b"!" * 25)
        assert call(0x100D40C0, eax=parent) == parent
        assert call(0x100D4150, 0, ecx=parent) & 255
        request = 0
        masks = (0, DOWN, DOWN)
        call(0x100D4030, 0, 0, ecx=parent)
        masks = (ENTER, ENTER, ENTER)
        call(0x100D4030, 0, 0, ecx=parent)
        assert request == 50 and word(parent + 196) == 1 and u.mem_read(NAME, 25) == initial
        request = 0
        assert call(0x10003070) == page and word(page) == 0x10291484
        assert call(0x100D3A70, 0, ecx=page) & 255
        callback = word(page + 996)
        assert len(allocations) == 15 and callback == allocations[-1] and word(callback) == page
        assert word(callback + 8) == SELECT and word(page + 128) == min(len(name) // 2, 11)
        return snapshot()

    def snapshot():
        nonlocal request, masks
        frame = word(page + 52)
        where = f"{case} frame {frame} ({commands[-1]})"
        fields = [frame, *words(page + 72, 9), *words(page + 128, 6)]
        fields.extend(word(callback + i) for i in (8, 16, 32, 40, 44, 52, 56))
        fields.extend(u.mem_read(callback + 48, 2))
        choices = string(page + 152, 841)
        assert not len(choices) % 2 and len(choices.decode("cp932")) * 2 == len(choices)
        name = bytes(u.mem_read(NAME, 25))
        leaving = request == -1
        assert u.mem_read(parent + 160, 32) == opening
        call(0x100D39F0, ecx=page)
        # Two titles, three help lines, 55 categories, two labels per name slot.
        warning = word(callback + 8) == WARN
        assert len(sprites) == 5 and len(labels) == 84 + len(choices) // 2 + warning
        if leaving:
            call(0x100D2F50, ecx=page)
            assert not word(page + 996) and callback in freed
            request = 0
            masks = (0, 0, 0)
            call(0x100D4030, 1, 0, ecx=parent)
            assert not request and word(parent + 196) == 1
            assert string(parent + 164, 25) == string(NAME, 25)
            call(0x100D4310, ecx=parent)
            assert len(sprites) == 8 and any(
                label[:2] == (460, 90) and label[-1] == string(NAME, 25) for label in labels
            )
            counts["parent_returns"] += 1
        assert u.mem_read(parent + 128, 32) == u.mem_read(cabinet + 248, 32) == opening
        state = Snapshot(*fields, int(leaving), name.hex(), (choices + b"\0").hex(),
                         u.mem_read(parent + 160, 32).hex())
        expected.append((where, state, (tuple(labels), tuple(sprites))))
        counts["snapshots"] += 1
        counts["labels"] += len(labels)
        counts["sprites"] += len(sprites)
        counts["warning_frames"] += int(state.handler == WARN)
        counts["picker_accepts"] += int(state.handler == PICK and state.queued == SELECT)
        labels.clear()
        sprites.clear()
        return state

    def step(pressed=0, repeated=None, held=None, resume=False):
        nonlocal masks
        if repeated is None:
            repeated = pressed
        if held is None:
            held = pressed | repeated
            # 100DCD80 exposes one held touch key. Directions outrank ENTER.
            if held & 15:
                held &= ~ENTER
        masks = pressed, held, repeated
        commands.append("step " + " ".join(map(str, (*masks, int(resume)))))
        call(0x100D3620, int(resume), 0, ecx=page)
        assert words(0x12477D3C, 3) == masks
        counts["updates"] += 1
        return snapshot()

    opening, callback = b"", 0
    exercise(reset, step, counts)
    assert counts["parent_returns"] == counts["scenes"]
    return commands, expected, dict(game_sha256=f.digest, **counts)


def exercise(reset, step, counts):
    """Reach all 48 nonblank groups and both fixed pages with merged TEST masks."""
    state = reset("all pages")
    for row in range(12):
        width = 3 if row == 7 else 5 if row < 10 else 1
        for col in range(width):
            assert (state.row, state.column) == (row, col)
            choices = bytes.fromhex(state.choices)[:-1]
            cells = len(choices) // 2
            assert 0 < cells <= 420
            counts["pages"] += 1
            counts["cells"] += cells
            counts["largest_page"] = max(counts["largest_page"], cells)
            if row >= 10:
                assert cells == (62, 107)[row - 10]
            key = ENTER if col % 2 == 0 else SERVICE
            assert step(key).queued == PICK
            assert step(0, UP).y == 0
            last_y, last_x = divmod(cells - 1, 25)
            for i in range(last_y):
                assert step(0, DOWN).y == i + 1
            assert step(0, DOWN).y == last_y
            assert step(LEFT).x == last_x and step(RIGHT).x == 0
            # Press and repeat are distinct channels. Move before accepting.
            state = step(SERVICE if key == ENTER else ENTER, LEFT)
            assert state.queued == SELECT and (state.x, state.y, state.scroll) == (0, 0, 0)
            assert bytes.fromhex(state.name).rstrip(b"\0").endswith(choices[-2:])
            if width > 1:
                state = step(0, RIGHT)
        assert state.column == 0
        state = step(DOWN)
    assert counts["pages"] == 50 and state.row == 12 and state.slot == 11
    assert step(ENTER).name.endswith("814000")
    assert step(DOWN).row == 13
    assert step(SERVICE).slot == 11 and step(ENTER).slot == 10
    assert step(SERVICE, DOWN).pop

    reset("empty exit")
    assert step(UP).row == 14
    assert not step(0, SERVICE).queued
    assert step(ENTER, 0).queued == WARN
    for tick in range(1, 62):
        s = step(SERVICE, DOWN)
        assert (s.handler, s.stepTicks, s.row, s.pop) == (WARN, tick, 14, 0)
        assert s.queued == (SELECT if tick == 61 else 0)
    assert step(UP).row == 13 and step(ENTER).slot == 0
    assert step(SERVICE, UP).name.startswith("814000")
    assert step(DOWN).row == 13 and step(ENTER, DOWN).pop

    reset("skipped cells and partial grid", bytes.fromhex("82a08341"))
    assert step(LEFT, 0).column == step(0, 0, LEFT).column == step(TEST).column == 0
    assert step(0, LEFT, resume=True).column == 4
    for row in (1, 2, 3, 4, 5, 6, 8):
        assert step(0, DOWN).row == row
    assert step(UP).row == 6 and step(RIGHT).column == 0
    assert step(DOWN).row == 7 and step(LEFT).column == 2 and step(RIGHT).column == 0
    for _ in range(7):
        step(UP)
    assert step(0, ENTER).handler == SELECT and step(SERVICE).queued == PICK
    assert step(0, SERVICE).handler == PICK and step(LEFT).x == 24
    assert step(DOWN).y == 0 and step(RIGHT).x == 0 and step(DOWN).y == 1
    assert step(LEFT).x == 19 and step(UP).y == 0
    assert step(ENTER).name.startswith("82a0834188ae00")
    assert step(UP).row == 14 and step(ENTER).pop

    reset("full overwrite and shorter return", bytes.fromhex("82a0") * 12)
    assert step(ENTER).queued == PICK
    assert step(SERVICE, RIGHT).name.endswith("829f00")
    assert step(UP).row == 14 and step(UP).row == 13
    for slot in (11, 10, 9):
        assert step(SERVICE).slot == slot
    assert step(DOWN).row == 14 and step(SERVICE).pop

    # The opening cursor divides the byte count by two even for a single-byte tail.
    assert reset("odd opening and retained column", b"ABC").slot == 1
    assert step(LEFT).column == 4 and step(UP).row == 14
    assert step(RIGHT).column == 4 and step(DOWN).row == 0
    assert step(UP).column == 4 and step(UP).row == 13
    assert step(SERVICE).name.startswith("41420000")
    assert step(UP).row == 12 and step(SERVICE, UP).queued == PICK
    assert step(ENTER).name.startswith("4142814100")
    assert step(UP).row == 10 and step(LEFT).column == 4
    assert step(SERVICE, UP).queued == PICK and step(ENTER, LEFT).name.startswith("41428141839300")
    for row in range(10, 15):
        assert step(DOWN).row == row
    assert step(ENTER).pop

    reset("unchanged return", bytes.fromhex("82a0"))
    assert step(SERVICE, UP).pop


def compare(executable, module, commands, expected, digest):
    try:
        with tempfile.TemporaryDirectory(prefix="test-shop-name-") as directory:
            lines = subprocess.check_output(
                [executable, "--batch", module], cwd=directory,
                input="\n".join(commands) + "\n", text=True, timeout=30,
            ).splitlines()
    finally:
        if hashlib.sha256(module.read_bytes()).hexdigest() != digest:
            raise RuntimeError("Game module changed during comparison")
    check_lines(expected, lines)


def check_lines(expected, lines):
    if __package__:
        from .verify_original_test_sound import check_draw
    else:
        from verify_original_test_sound import check_draw

    if len(lines) != len(expected):
        raise AssertionError(f"Expected {len(expected)} snapshots, received {len(lines)}")
    for (where, state, draw), line in zip(expected, lines, strict=True):
        fields = line.split()
        if len(fields) != len(state) + 1:
            raise AssertionError(f"{where} received {len(fields)} fields")
        for key, value, native in zip(Snapshot._fields, state, fields[:-1], strict=True):
            ref = str(value)
            if ref != native:
                start = next((i for i, pair in enumerate(zip(ref, native)) if pair[0] != pair[1]),
                             min(len(ref), len(native)))
                raise AssertionError(f"{where} {key} offset {start} "
                                     f"original {ref[start:start+48]!r}, native {native[start:start+48]!r}")
        check_draw(where, draw, fields[-1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--executable", type=Path)
    mode.add_argument("--reference-only", action="store_true")
    parser.add_argument("--dependencies", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    if args.executable:
        executable = args.executable.resolve(strict=True)
        if executable.is_relative_to(root) or executable.name.lower() not in (
            "rboriginaltestshopname", "rboriginaltestshopname.exe",
        ):
            raise ValueError("Use the native scene 50 test executable outside the game directory")
    if args.dependencies:
        sys.path.insert(1, str(args.dependencies.resolve(strict=True)))
    if args.report and (args.report.exists() or args.report.resolve().is_relative_to(root)):
        raise ValueError("Use a new report outside the game directory")
    commands, expected, counts = reference(root)
    if args.executable:
        compare(executable, root / "modules/reflecbeat.dll", commands, expected, counts["game_sha256"])
    result = dict(
        status="reference-only" if args.reference_only else "passed", **counts,
        limits="Merged TEST masks, in-memory menu dispatch, fixed parent area 0 and CRT copies. "
        "Checks active choice bytes, name, callbacks, draw calls and parent edit record. "
        "No hardware, persistence, service calls, pixels or full scene runner.",
    )
    if args.report:
        with args.report.open("x", encoding="utf8") as report:
            json.dump(result, report, indent=2)
            report.write("\n")
    print("Original TEST shop name", result)


if __name__ == "__main__":
    main()

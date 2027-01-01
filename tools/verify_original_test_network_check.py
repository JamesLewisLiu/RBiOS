"""Compare TEST scene 49 with isolated, hash-pinned x86 and synthetic snapshots."""

import argparse
from collections import Counter
from itertools import chain
import json
import os
from pathlib import Path
import struct
import subprocess
import sys


def reference(root):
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
    u.mem_map(0, 4096, UC_PROT_READ | UC_PROT_WRITE)  # Factory SEH chain.
    page, font, panel, slots = (f.scratch + i * 4096 for i in (8, 10, 11, 12))
    switches = panel + 256
    stub = f.end + 0x1000
    commands, expected, labels, allocations = [], [], [], []
    counts = Counter()
    selectors = (0, 3, 4, 5, 8, 9)
    empty = ((0, 0, 0),) * 3
    peers, ips = empty, (0,) * 6
    seconds = mask = participation = callback = popped = 0
    mac = domain = "-"

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def string(p):
        text, nul, _ = bytes(u.mem_read(p, 128)).partition(b"\0")
        assert nul
        return text

    def hook(pc, action, pop=0, iat=False):
        nonlocal stub
        if iat:
            put(pc, stub)
            pc = stub
            stub += 16

        def visit(uc, address, size, ctx):
            sp = uc.reg_read(SP)
            result = action(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, (result or 0) & 0xFFFFFFFF)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, word(sp))

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        assert a(1) == (548, 20, 180, 180, 180, 180, 180, 72)[len(allocations)]
        block = page + 1024 * len(allocations)
        allocations.append(block)
        return block

    def clear(a):
        assert a(2) == 0 and a(3) in (64, 192)
        u.mem_write(a(1), bytes(a(3)))
        return a(1)

    def write(p, text, size):
        assert len(text) < size
        u.mem_write(p, text + b"\0")
        return len(text)

    def button_name(a):
        assert a(2) == 64
        write(a(1), string(a(3)), a(2))

    def clock(a):
        assert a(1) == 0
        millis = seconds * 1000
        u.reg_write(DX, millis >> 32)
        return millis

    def lookup(a):
        index = (b"router", b"center", b"server").index(string(a(1)))
        return index + 1 if mask & (1 << index) else 0

    def snapshot(a):
        assert 1 <= a(1) <= 3 and mask & (1 << (a(1) - 1))
        u.mem_write(a(2), struct.pack("<3I12x", *peers[a(1) - 1]))
        counts["peer_reads"] += 1

    def copy_snapshot(a):
        assert a(3) == 24 and a(1) in (0x10A70FA8, 0x10A70FC0, 0x10A70FD8)
        u.mem_write(a(1), bytes(u.mem_read(a(2), 24)))
        return a(1)

    def refresh(a):
        assert 1 <= a(1) <= 3
        counts["refresh_requests"] += 1

    def adapter(a):
        key, dest, size = a(1), a(2), a(3)
        if key == 10:
            assert size == 4
            put(dest, 0)
            return 0
        if key == 1:
            assert size == 24
            if mac == "-":
                return 0
            raw = bytes.fromhex(mac)
            assert len(raw) == 6
            u.mem_write(dest, raw)
            return len(raw)
        assert size == 16
        value = ips[selectors.index(key)]
        if not value:
            return 0  # Exercise the original 0.0.0.0 fallback.
        put(dest, value)
        return 4

    def params(a):
        assert word(a(2)) == 1024
        if domain == "-":
            return 1
        write(a(1) + 132, domain.encode("ascii"), 32)
        return 0

    def format_address(a):
        fmt = string(a(4))
        assert a(2) == 32 and (a(3), fmt) in (
            (15, b"%d.%d.%d.%d"), (17, b"%X%X:%X%X:%X%X:%X%X:%X%X:%X%X"),
        )
        args = tuple(a(5 + i) for i in range(fmt.count(b"%")))
        return write(a(1), fmt % args, a(3) + 1)

    def format_counts(a):
        fmt = string(a(3))
        assert a(2) == 32 and fmt == b"%d/%d(%d percent)"
        # 100D4F90 sign-extends the percentage byte before the three %d arguments.
        args = struct.unpack("<3i", u.mem_read(u.reg_read(SP) + 16, 12))
        return write(a(1), fmt % args, a(2))

    def format_label(a):
        assert a(1) == 0x10A73710 and a(2) == 3000
        text = string(a(3))
        if text == b"%s":
            text = string(word(a(4)))
        assert b"%" not in text
        return write(a(1), text, a(2))

    def label(a):
        assert a(1) == font and not word(font + 8)
        r, g, b, alpha, x, y = struct.unpack("<4f2I", u.mem_read(font + 12, 24))
        color = int(alpha * 255) << 24 | int(r * 255) << 16 | int(g * 255) << 8 | int(b * 255)
        labels.append((x, y, color, word(font + 4), word(font), string(0x10A73710)))

    def pop(a):
        nonlocal popped
        assert u.reg_read(CX) == page and not a(1) and not popped
        popped = 1
        counts["pop_requests"] += 1

    def unexpected_sprite(a):
        raise AssertionError("NETWORK CHECK drew a button")

    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, button_name)
    hook(0x10189724, clear, iat=True)
    hook(0x10189708, clock, iat=True)
    hook(0x1018955C, lookup, iat=True)
    hook(0x10189558, snapshot, iat=True)
    hook(0x101896F8, copy_snapshot, iat=True)
    hook(0x10189554, refresh, iat=True)
    hook(0x101896EC, adapter, iat=True)
    hook(0x10189070, params, 8, iat=True)
    hook(0x10189530, lambda a: participation, iat=True)
    hook(0x10189720, lambda a: write(a(1), string(a(2)), a(3)), iat=True)
    hook(0x10189730, format_counts, iat=True)
    hook(0x1002F841, format_address)
    hook(0x1002F9B6, format_label)
    hook(0x10076060, label, 4)
    hook(0x1002AC30, unexpected_sprite, 24)
    hook(0x10068190, pop, 4)
    put(0x12477E90, font)
    put(0x10A74358, switches)
    put(0x1247901C, panel)
    put(panel + 0xD4, slots)
    u.reg_write(UC_X86_REG_FPCW, 0x27F)
    for pc in (0x101856D0, 0x10186640, 0x10186670, 0x101866A0):
        call(pc)
    assert [word(0x10291284 + i) for i in (52, 60, 64)] == [0x100D5530, 0x100D52D0, 0x100D5320]

    def reset(region=0, start=0, present=7, baseline=empty):
        nonlocal seconds, mask, peers, callback, popped
        seconds, mask, peers, popped = start, present, baseline, 0
        commands.append(" ".join(map(str, ("reset", region, start, present, *chain(*peers)))))
        counts["scenes"] += 1
        allocations.clear()
        u.mem_write(page, bytes(8192))
        u.mem_write(page + 128, b"\xA5" * (548 - 128))
        put(0x102AEDC8, region)
        assert call(0x10002FE0) == page and word(page) == 0x10291284
        assert not any(u.mem_read(page + 128, 548 - 128))
        assert call(0x100D5530, (0,), ecx=page) & 255
        callback = word(page + 544)
        assert len(allocations) == 8 and callback == allocations[-1] and word(callback) == page
        assert word(callback + 8) == 0x100D4CB0 and word(0x10A70FFC) & 0x38 == mask << 3
        assert word(0x10A70FF0) == start

    def step(now, samples=empty, state=-1, service=0, touch=0, addresses=(0,) * 6,
             mac_hex="-", domain_name="-"):
        nonlocal seconds, peers, participation, ips, mac, domain
        seconds, peers, participation = now, samples, state
        ips, mac, domain = addresses, mac_hex, domain_name
        commands.append(" ".join(map(str, ("step", now, state, service, touch,
                                           *chain(*peers), *ips, mac, domain))))
        assert not popped
        queued = word(callback + 32)
        put(switches + 8, service << 15)
        put(switches + 12, service << 15)
        slot = slots + 4 + 14 * 64
        put(slot, int(touch != 0))
        put(slot + 4, 14)
        put(slot + 32, int(touch in (1, 3)))
        put(slot + 56, int(touch == 3))
        put(0x12479018, 0xFFFFFFFF)
        call(0x100D52D0, (0, 0), ecx=page)
        assert popped == bool(queued)
        assert word(0x12479018) == (14 if not popped and not service and touch == 1 else 0xFFFFFFFF)
        assert word(callback + 32) == (0x100D4990 if not popped and (service or touch == 1) else 0)
        fields = (popped, word(callback + 8), word(callback + 32), word(page + 52),
                  word(callback + 52), word(callback + 56))
        labels.clear()
        call(0x100D5320, ecx=page)
        show_participation = word(0x102AEDC8) != 3
        assert len(labels) == (43 if show_participation else 41)
        assert all(row[1] == 72 and row[3:5] == (1, 7) for row in labels[4:11])
        assert [y for x, y, *_ in labels if x == 70 and y < 376] == list(range(70, 376, 18))
        counts["snapshots"] += 1
        counts["labels"] += len(labels)
        counts["participation_pairs"] += show_participation
        where = f"scene {counts['scenes']} frame {fields[3]} ({commands[-1]})"
        raw = b"".join(struct.pack("<5I", *row[:5]) + row[5] + b"\0" for row in labels)
        expected.append((where, [*map(str, fields), raw.hex()]))

    # Selector order differs from the on-screen order. All addresses are synthetic.
    addresses = tuple(int.from_bytes(bytes(octets), "little") for octets in (
        (192, 0, 2, 17), (255, 255, 255, 0), (192, 0, 2, 1),
        (203, 0, 113, 254), (198, 51, 100, 8), (198, 51, 100, 9),
    ))
    baseline = ((3, 11, 10), (1, 22, 20), (2, 33, 30))
    live = ((3, 14, 12), (2, 29, 25), (3, 41, 38))
    for region in range(4):
        for present in range(8):
            reset(region, 37, present, baseline)
            for state, now in enumerate((37, 38, 38, 43, 44, 45), start=-1):
                step(now, live if state % 2 else baseline, state, addresses=addresses,
                     mac_hex="020aBc00f1e2", domain_name="fixture.invalid")

    # Exercise each combination of the three links at all three arrow positions.
    # Also vary the availability of each adapter field independently of peer reads.
    reset()
    mixed = (0, 0xFFFFFFFF, 0, addresses[3], 0, addresses[5])
    for links in range(8):
        samples = tuple((3 if links & (1 << i) else 0xFFFFFFFF, 10 + i, 8 - i)
                        for i in range(3))
        now = 3 * links + 1
        step(now, samples, 1, addresses=mixed, domain_name="a" * 23 + ".invalid")
        step(now + 1, samples, 2, addresses=addresses, mac_hex="020001020304")
        step(now + 2, samples, 3)

    # No sends, only one sender, same-second changes, skipped and reversed clocks.
    reset()
    step(0, live)
    step(1, ((3, 0, 4), (3, 0, 2), (3, 0, 1)))
    step(2, ((1, 1, 0), (3, 0, 0), (3, 0, 0)))
    step(2, empty)
    step(9, ((3, 0, 0), (0, 3, 2), (2, 0, 0)))
    step(4, ((3, 0, 0), (3, 0, 0), (3, 5, 4)))

    # Wrapping deltas, signed decimal output, 32-bit multiply and signed byte rates.
    reset(start=5000000, baseline=((0, 0xFFFFFFFE, 0xFFFFFFFD), (3, 30, 18), (3, 99, 93)))
    step(5000001, ((3, 2, 1), (3, 32, 21), (1, 98, 92)))
    step(5000002, ((3, 3, 0xFFFFFFFD), (1, 31, 42949691), (3, 0x80000063, 94)))

    for service in range(2):
        for touch in range(4):
            reset()
            step(1, live, 3, service, touch, addresses, "02ffeeddccaa", "test.invalid")
            if not service and touch != 1:
                step(1, live, 2, touch=2)
                step(2, live, 1, touch=3)
                step(3, live, 0, touch=1)
            step(4, baseline)
            assert popped and word(callback + 52) == word(callback + 56) == 1

    return commands, expected, dict(game_sha256=f.digest, **counts)


def compare(executable, root):
    commands, expected, result = reference(root)
    output = subprocess.check_output(
        [executable, "--batch", root / "modules/reflecbeat.dll"],
        input="\n".join(commands) + "\n", text=True, timeout=30,
    ).splitlines()
    assert len(output) == len(expected), (len(output), len(expected))
    names = "popped currentHandlerVA queuedHandlerVA ticks handlerTicks stepTicks hexlabels".split()
    for (where, original), line in zip(expected, output, strict=True):
        fields = line.split()
        assert len(fields) == len(names), f"{where} expected 7 fields, got {len(fields)}"
        for key, ref, native in zip(names, original, fields, strict=True):
            if ref != native:
                start = next((i for i, pair in enumerate(zip(ref, native)) if pair[0] != pair[1]),
                             min(len(ref), len(native)))
                raise AssertionError(f"{where} {key} offset {start}: "
                                     f"x86 {ref[start:start+64]}, native {native[start:start+64]}")
    return result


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
        "rboriginaltestnetworkcheck.exe", "rboriginaltestnetworkcheck",
    ):
        raise ValueError("Use the native scene 49 test executable outside the game directory")
    if args.dependencies:
        sys.path.insert(1, str(args.dependencies.resolve(strict=True)))
    if args.report and args.report.resolve().is_relative_to(root):
        raise ValueError("Write the comparison report outside the game directory")
    result = dict(status="passed", **compare(executable, root),
                  limits="Scene 49 with synthetic time, peer counters, adapter and input data. "
                         "Captures labels and pop requests only. No transport, devices or pixels.")
    if args.report:
        with args.report.open("x", encoding="utf8") as report:
            json.dump(result, report, indent=2)
            report.write("\n")
    print("PASS original TEST network check", result)


if __name__ == "__main__":
    main()

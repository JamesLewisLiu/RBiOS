"""Compare the original sheet sound table, cursor, bank and four playback lanes.

The fixture supplies the existing bounded sheet allocator, intercepts the
audio output calls and does not open a device or a network connection.
"""

from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from itertools import product
import random
import struct
import subprocess
import sys

import verify_sheet as pe
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EBX, UC_X86_REG_EDI,
                                UC_X86_REG_EIP, UC_X86_REG_ESI, UC_X86_REG_ESP)


def compare(program, mode, commands, expected):
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = pe.ROOT / ".build" / (program + suffix)
    rows = subprocess.check_output([exe, mode], input="\n".join(commands) + "\n", text=True).splitlines()
    assert len(rows) == len(expected), (len(rows), len(expected))
    for i, (row, want) in enumerate(zip(rows, expected)):
        got = list(map(int, row.split()))
        if got != want:
            delta = [(j, a, b) for j, (a, b) in enumerate(zip(want, got)) if a != b]
            raise AssertionError((program, i, len(want), len(got), delta[:5]))


def sample_tables():
    base = pe.GAME_ROOT / "data/sound/ply2"
    paths = sorted(base.glob("*.ply"))
    assert paths
    selected = {base / "rb6_tutorial_b.ply", max(paths, key=lambda p: p.stat().st_size)}
    for suffix in ("b", "m", "h", "w"):
        group = [p for p in paths if p.stem.endswith("_" + suffix)]
        selected.update(group[i] for i in (0, len(group)//3, len(group)//2, -1))
    # High counts of normal hits, holds, bigbangs, ties and Switch ends
    # identified by the full 2,309-chart inventory on both player sides.
    for name in ("3t61_shure_m", "5z05_sachiko_b", "3t09_kagachi_b",
                 "3t09_kagachi_m", "6k20_sota_w"):
        selected.add(base / (name + ".ply"))
    return [("bmhw".index(p.stem[-1]), p.name) for p in sorted(selected)]


def verify_batch(entries):
    commands, expected = [], []
    events, reads = Counter(), 0
    for (diff, name), side in product(entries, range(2)):
        raw = (pe.GAME_ROOT / "data/sound/ply2" / name).read_bytes()
        pe.original(raw, side, diff, 77, sound_only=True)
        sheet = pe.sheet
        count, rows = pe.read(sheet+156), pe.read(sheet+152)
        result = [count]
        ticks = {-150, 0}
        for i in range(count):
            tick, kind = pe.si(rows+8*i), pe.si(rows+8*i+4)
            result.extend((tick, kind))
            if tick != 0x7FFFFFFF:
                events[kind] += 1
                ticks.update((tick-1, tick, tick+1))
        for tick in sorted(ticks):
            result.extend((pe.call(0x10149230, edx=sheet, ebx=tick), pe.read(sheet+160)))
        reads += len(ticks)
        commands.append(f"R {side} {diff} 77 {raw.hex()} {len(ticks)} " + " ".join(map(str, sorted(ticks))))
        expected.append(result)
    try:
        compare("rbmusicsheet", "--batch", commands, expected)
    except AssertionError as exc:
        raise AssertionError((entries[exc.args[0][1]//2], exc.args[0])) from exc
    return len(commands), reads, events


def verify_tables():
    if "--catalog" not in sys.argv:
        count, reads, events = verify_batch(sample_tables())
    else:
        suffix = ".exe" if sys.platform == "win32" else ""
        exe = pe.ROOT / ".build" / ("rbmusicsheet" + suffix)
        listing = subprocess.check_output([exe, "--sound-list", pe.GAME_ROOT], text=True)
        rows = [(int(diff), name) for diff, name in (r.split(maxsplit=1) for r in listing.splitlines())]
        assert len(rows) == 2309
        count, reads, events = 0, 0, Counter()
        with ProcessPoolExecutor(max_workers=2) as pool:
            for n, queries, kinds in pool.map(verify_batch, [rows[i:i+16] for i in range(0, len(rows), 16)]):
                count += n
                reads += queries
                events.update(kinds)
                if count % 512 == 0:
                    print(f"Checked {count} sound tables", flush=True)
    assert all(events[k] for k in (0, 1, 3, 4))
    print(f"PASS {count} sound tables, {reads} cursor reads and {dict(events)} timed rows")


def verify_lanes():
    game, bank = pe.scratch+0x2000, pe.manager
    sound_rows = pe.scratch + 0x3000
    pe.put(pe.note, pe.vtable)
    pe.put(pe.note+160, pe.chart)
    pe.put(pe.vtable+152, 0x10158910)
    pe.put(0x12479294, bank)
    pe.put(0x10A71058, pe.config)
    pe.put(0x10A71F9C, 0)
    pe.put(game+60, pe.sheet)
    pe.put(game+76, bank)
    pe.put(pe.sheet+152, sound_rows)
    pe.put(pe.sheet+156, 1)
    pe.put(pe.chart+328, 0)
    commands, expected, played = [], [], []
    rng = random.Random(20191211)

    def output(cpu, pc, size, context):
        if pc == 0x1006BC80:
            assert pe.read(cpu.reg_read(UC_X86_REG_ESP)+4) == 50
            played.append(cpu.reg_read(UC_X86_REG_EAX))
        pe.ret()

    hooks = [pe.u.hook_add(UC_HOOK_CODE, output, begin=pc, end=pc)
             for pc in (0x10051CF0, 0x1006BC80)]
    try:
        for option, gauge, level in product(range(15), (0, 1, 4), (0, 10, 99, 100)):
            pe.u.mem_write(pe.config, bytes(12000))
            pe.put(pe.config+0x3EC, option)
            pe.put(pe.config+0x438, gauge)
            pe.put(pe.config+0x3FC, level)
            pe.call(0x10163BA0, eax=bank)
            pe.call(0x10163DE0, (bank,))
            expected.append([pe.read(bank+i) for i in range(8, 60, 4)])
            commands.append(f"64 {option} {gauge} {level}")
            for tick in range(64):
                kind, grade = rng.randrange(5), rng.randrange(5)
                reason = rng.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12])
                direction = rng.choice([-1, 0, 1])
                rival = rng.choice([0, 1, 3, 4, 6])
                pe.put(pe.chart+288, kind)
                pe.put(pe.note+372, direction)
                pe.put(0x12479308, tick)
                pe.put(pe.sheet+160, 0)
                pe.put(sound_rows, tick)
                pe.put(sound_rows+4, rival)
                pe.call(0x10163B70, eax=bank)
                pe.call(0x1015E620, (pe.note, grade, reason))
                # 1015F8C0 reaches this block after the scored local event.
                # The two unscored Switch changes return before this point.
                if reason not in (7, 8) or grade == 3:
                    pe.put(game+184, gauge)
                    for reg, value in ((UC_X86_REG_EDI, game), (UC_X86_REG_EBP, pe.note),
                                       (UC_X86_REG_ESI, grade), (UC_X86_REG_EBX, 0),
                                       (UC_X86_REG_ESP, pe.stack+60000)):
                        pe.u.reg_write(reg, value)
                    pe.u.emu_start(0x1015F9E5, 0x1015FA24, count=200)
                    assert pe.u.reg_read(UC_X86_REG_EIP) == 0x1015FA24
                pe.call(0x1015E7C0, ecx=game)
                assert pe.read(pe.sheet+160) == 1
                lanes = [pe.read(bank+off) for off in (60, 72, 80, 88)]
                played.clear()
                pe.call(0x10163CE0, esi=bank)
                assert played == [v for v in lanes if v != 9472]
                commands.append(f"{tick} {kind} {grade} {reason} {direction} {rival}")
                expected.append(lanes)
    finally:
        for hook in hooks:
            pe.u.hook_del(hook)
    compare("rbstagesound", "--lanes", commands, expected)
    print(f"PASS {len(expected)//65} original bank setups and {len(expected)//65*64} ordered lane updates")


if __name__ == "__main__":
    verify_tables()
    verify_lanes()

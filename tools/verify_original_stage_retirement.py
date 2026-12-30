"""Compare isolated 1015FB80 retirement callbacks with --stage-retirement.

Set RBIOS_GAME_ROOT to the supplied build. Each age starts with clear flags
and tick 1500. The original clock and note cleanup run against scratch actors.
"""

import argparse
import subprocess
import sys

from original_score_fixture import ROOT, call, end, put, scratch, u
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_EBX as BX, UC_X86_REG_ECX as CX,
    UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)


CLOCK = 0x12479308
AGES = (0, 1, 2, 119, 120, 121)


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def oracle():
    game, callback, sides, pool, table, panel, sound = (scratch + 0x5000 + i * 256 for i in range(7))
    player0, player1 = scratch + 0x6000, scratch + 0x6100
    primary, secondary = scratch + 0x7000, scratch + 0x8000
    note0, note1 = scratch + 0x9000, scratch + 0x9100
    put(0x10A71F9C, sound)
    for offset, owner in ((4, callback), (80, sides), (88, panel), (200, pool)):
        put(game + offset, owner)
    put(sides + 12, player0)
    put(sides + 16, player1)
    put(pool + 4, primary)
    put(pool + 36, secondary)
    put(pool + 28, 0)  # Already sorted. No sort or actor creation in this fixture.
    # Let 101577D0 walk two live notes with an empty slot between them.
    put(primary + 1128, 3)
    put(primary + 100, note0)
    put(primary + 104, 0)
    put(primary + 108, note1)
    for owner in (game, primary, secondary, panel, note0, note1):
        put(owner, table)

    flags = {player0 + 128: "retired0", player1 + 128: "retired1", game + 176: "done"}
    methods = {(primary, 12): "primary", (secondary, 12): "secondary",
               (game, 60): "game+60", (game, 56): "game+56", (panel, 12): "panel",
               (note0, 108): "note0", (note1, 108): "note1"}
    order = []

    def flag_write(cpu, access, address, size, value, context):
        assert size == 1 and value == 1
        order.append(flags[address])

    def receive(cpu, pc, size, slot):
        nonlocal cue
        if slot is not None:
            order.append(methods[cpu.reg_read(CX), slot])
            return  # Scratch ret
        if pc == 0x10148FB0:
            assert cpu.reg_read(AX) == CLOCK and read(CLOCK) == 1500
            order.append("clock")
            return
        if pc == 0x101577D0:
            assert cpu.reg_read(BX) == pool and read(CLOCK) == 1501
            order.append("cleanup")
            return

        sp = cpu.reg_read(SP)
        if pc == 0x100522F0:
            assert read(sp + 4) == 0
            order.append("stop")
        elif pc == 0x100539B0:
            # 1015FBBF loads slot 227. Undo the command split in 1006BC80.
            index, variation = cpu.reg_read(AX), read(sp + 4)
            assert (index, variation) == (0xE3, 0)
            cue = 0x2000 + 80 * index + variation
            order.append("cue")
        else:
            assert pc == 0x1006AF80
            order.append("mirror")
        cpu.reg_write(AX, 0)  # Successful sound call takes the selection mirror path.
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + (4 if pc == 0x1006AF80 else 8))

    hooks = [u.hook_add(UC_HOOK_MEM_WRITE, flag_write, begin=p, end=p) for p in flags]
    for slot in (12, 56, 60, 108):
        pc = end + 0x500 + slot
        put(table + slot, pc)
        u.mem_write(pc, b"\xc3")
        hooks.append(u.hook_add(UC_HOOK_CODE, receive, slot, begin=pc, end=pc))
    for pc in (0x100522F0, 0x100539B0, 0x1006AF80, 0x10148FB0, 0x101577D0):
        hooks.append(u.hook_add(UC_HOOK_CODE, receive, begin=pc, end=pc))

    rows = []
    original_cw = u.reg_read(CW)
    try:
        u.reg_write(CW, 0x027F)
        for age in AGES:
            order.clear()
            cue = 0
            for address in flags:
                u.mem_write(address, b"\x00")
            put(callback + 32, age)
            u.mem_write(CLOCK, bytes(76))
            put(CLOCK, 1500)
            put(CLOCK + 20, 0x42F00000)  # 120 BPM, no tempo changes or scheduled audio
            call(0x1015FB80, (0,), ecx=game)

            prefix = ["retired0", "retired1", "stop", "cue", "mirror"] if age == 0 else []
            if age >= 120:
                prefix.append("done")
            expected = prefix + ["primary", "secondary", "game+60", "game+56", "panel",
                                 "clock", "cleanup", "note0", "note1"]
            assert order == expected, (age, expected, order)
            state = tuple(u.mem_read(p, 1)[0] for p in flags)
            result = (*state, order.count("stop"), cue, read(CLOCK))
            assert result == (int(age == 0), int(age == 0), int(age >= 120),
                              int(age == 0), 26352 if age == 0 else 0, 1501), (age, result)
            rows.append((age, result))
    finally:
        for hook in hooks:
            u.hook_del(hook)
        u.reg_write(CW, original_cw)
    return rows


def compare(rows):
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rboriginalprocesses" + suffix)
    commands = "".join(f"{age}\n" for age, _ in rows)
    lines = subprocess.check_output([exe, "--stage-retirement"], input=commands,
                                    text=True, timeout=30).splitlines()
    if len(lines) != len(rows):
        raise AssertionError(f"Expected {len(rows)} retirement rows, got {len(lines)}")
    for (age, expected), line in zip(rows, lines):
        if tuple(map(int, line.split())) != expected:
            raise AssertionError(f"Age {age}, x86 {expected}, native {line!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oracle-only", action="store_true")
    args = parser.parse_args()
    rows = oracle()
    if not args.oracle_only:
        compare(rows)
    mode = "x86 only" if args.oracle_only else "x86 and native"
    print(f"PASS {len(rows)} stage retirement callbacks, flags, audio and actor order ({mode})")

"""Compare native collision events with the original wall-actor chain in isolation."""

from itertools import product
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, chart, end, note, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EIP, UC_X86_REG_ESP,
                                UC_X86_REG_FPCW)


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def check_rejected_chain(exe, motion):
    # Run the real 1015B3F0 decision and 10158A20 walk. Supply the
    # flick outcome at its call boundary, before position integration.
    put(note+144, 1)
    put(note+196, 100)
    put(note+212, motion)
    put(motion+44, 1)
    put(chart+300, 8)
    put(chart+304, 0xffff)
    put(chart+328, 1)
    actors = [scratch+0x4000+1024*i for i in range(4)]
    for parent, actor in zip([note]+actors, actors):
        put(parent+252, actor)
        put(actor+160, actor+512)
    put(actors[-1]+252, 0)

    def flick(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        assert read(sp+4) == note
        cpu.reg_write(UC_X86_REG_EAX, accepted)
        cpu.reg_write(UC_X86_REG_ESP, sp+8)
        cpu.reg_write(UC_X86_REG_EIP, read(sp))

    handle = u.hook_add(UC_HOOK_CODE, flick, begin=0x1015A9F0, end=0x1015A9F0)
    commands, expected = [], []
    for holds, tops, accepted, age in product(range(16), range(16), range(2), (2, 3, 4)):
        for i, actor in enumerate(actors):
            put(actor+512+288, (holds >> i) & 1)
            put(actor+512+284, (tops >> i) & 1)
            put(actor+416, 0)
        put(0x12479308, 100+age)
        u.reg_write(UC_X86_REG_ECX, note)
        u.reg_write(UC_X86_REG_ESP, scratch+0xf000)
        u.emu_start(0x1015B3F0, 0x1015B4DA, count=500)
        assert u.reg_read(UC_X86_REG_EIP) == 0x1015B4DA
        commands.append(f"{holds} {tops} {accepted} {age}")
        expected.append(sum(read(actor+416) << i for i, actor in enumerate(actors)))
    u.hook_del(handle)
    rows = subprocess.check_output([exe, "--chain"], input="\n".join(commands)+"\n", text=True)
    assert list(map(int, rows.split())) == expected
    print(f"PASS {len(expected)} linked top hold transitions")


def main():
    motion, panel, pool, queue, manager, table, clip = (
        scratch + i*0x1000 for i in range(2, 9)
    )
    actors = scratch+0x9000
    entries = queue+32
    put(0x12479298, panel)
    put(0x124792A0, manager)
    put(note+212, motion)
    put(panel+140, queue)
    put(panel+148, pool)
    put(queue+4, entries)
    put(queue+8, 512)
    put(clip, table)
    u.reg_write(UC_X86_REG_FPCW, 0x027F)
    call(0x100A4C90)
    for side in range(2):
        free = clip+128+side*8
        put(manager+28+24*(13+side), free)
        put(free, clip)
        for destination in (*range(9), *range(16, 25), *range(28, 35)):
            index = 2*destination+side
            actor = actors+128*index
            put(pool+100+4*index, actor)
            put(actor, 0x1028EADC)
            call(0x10148150, (side, destination, panel), ecx=actor)

    # Preserve the game's queue, original slot acquisition and release.
    # Only the display and end-of-movie interfaces use scratch receivers.
    for offset, size in ((16, 4), (20, 4), (28, 8)):
        put(table+offset, end+offset)
        u.mem_write(end+offset, b"\xc2"+struct.pack("<H", size))
    events = []
    finished = False

    def display(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        if pc == end+28:
            events.append((read(sp+4),read(sp+8)))
            return
        pop = 0
        if pc == 0x100298F0:
            cpu.reg_write(UC_X86_REG_EAX, int(finished))
        else:
            assert read(sp+4) == 1
            pop = 8 if pc == 0x10029800 else 4
        cpu.reg_write(UC_X86_REG_EIP, read(sp))
        cpu.reg_write(UC_X86_REG_ESP, sp+4+pop)

    for pc in (end+28, 0x100298F0, 0x10029800, 0x100297B0):
        u.hook_add(UC_HOOK_CODE, display, begin=pc, end=pc)
    commands, expected = [], []
    seen, repeated = set(), 0
    for dest, side, option, count in product(range(-2, 37), range(2), range(3), range(4)):
        for times in ((4.5, 5.25, 5.49), (4.49, 5.25, 6.), (4., 5.5, 4.5), (3., 4., 6.)):
            # The separate extension time always matches. It has no index.
            tick, extra = 5, 5.0
            ids = (dest, 18, 31)
            put(motion+12, tick)
            put(motion+32, count)
            u.mem_write(motion+324, struct.pack("<3f", *times))
            u.mem_write(motion+76, struct.pack("<3i", *ids))
            u.mem_write(motion+348, struct.pack("<f", extra))
            put(note+236, option)
            put(chart+328, side)
            events.clear()
            call(0x10159CA0, esi=note)
            index = -1
            if read(queue+12):
                assert read(queue+12) == 1
                actor = read(entries)
                index, actual_side = divmod((actor-actors)//128, 2)
                assert actual_side == side and read(actor+112) == 13+side
                seen.add((index,side))
                xy = (read(actor+100),read(actor+104))
                assert events == [xy]
                call(0x10159CA0, esi=note)
                assert read(queue+12) == 1 and read(manager+912) == 1
                assert events == [xy, xy]
                repeated += 1
                finished = False
                call(0x101480A0, ecx=actor)
                assert read(actor+20) & 255
                finished = True
                call(0x101480A0, ecx=actor)
                assert not (read(actor+20) & 255) and not read(manager+912)
                put(queue+12, 0)
                put(entries, 0)
            else:
                assert not events
            commands.append(" ".join(map(str, (tick, option, side, count, *times, *ids, extra))))
            expected.append(index)

    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rbnoteframe" + suffix)
    result = subprocess.check_output([exe, "--walls"], input="\n".join(commands)+"\n", text=True)
    actual = list(map(int, result.split()))
    assert len(actual) == len(expected)
    for command, want, got in zip(commands, expected, actual):
        if want != got:
            raise AssertionError((command, want, got))
    assert len(seen) == 50
    check_rejected_chain(exe, motion)
    print(f"PASS {len(actual)} reflection cases, {len(seen)} wall actors and {repeated} restarts")


if __name__ == "__main__":
    main()

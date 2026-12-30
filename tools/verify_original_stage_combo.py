"""Compare combo launch, completion and audio commands with isolated original code.

Only the AFP playback queries and sound device calls use scratch receivers.
Input commands and expected output are kept in memory.
"""

from itertools import product
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, end, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX
from unicorn.x86_const import UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def compare(mode, commands, expected):
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rboriginalprocesses" + suffix)
    lines = subprocess.check_output([exe, mode], input="\n".join(commands)+"\n", text=True).splitlines()
    assert len(lines) == len(expected)
    for i, (row, want) in enumerate(zip(lines, expected)):
        actual = list(map(int, row.split()))
        if actual != want:
            raise AssertionError((mode, i, want, actual))


def stage_end():
    game, panel, combo, sheet = (scratch + i*0x1000 for i in range(2, 6))
    put(game+60, sheet)
    put(game+88, panel)
    put(panel+108, combo)
    put(combo, 0x1028E6D4)
    commands, expected = [], []
    for tick, minimum, created, flags in product((899, 900, 1500, 1559, 1560, 1561),
                                                  (900, 1561), (99, 100, 101), range(32)):
        retired, active, done, wait, peer = [(flags >> i) & 1 for i in range(5)]
        put(0x12479308, tick)
        put(0x1247930C, minimum)
        put(sheet+80, 900)
        put(sheet+64, 100)
        put(game+108, created)
        for address, value in ((game+177, retired), (combo+20, active), (combo+22, done),
                               (game+101, wait), (game+136, peer)):
            u.mem_write(address, bytes([value]))
        values = (tick, minimum, 900, created, 100, retired, active, done, wait, peer)
        commands.append(" ".join(map(str, values)))
        expected.append([call(0x1015EA10, ecx=game) & 255])
    compare("--stage-end", commands, expected)
    print(f"PASS {len(expected)} stage exit decisions")


def combo_sequences():
    actor, array, movies, table = (scratch + i*0x1000 for i in range(6, 10))
    put(table+148, end+0x700)
    for i in range(19):
        clip = movies+16*i
        put(array+4*i, clip)
        put(clip, table)
    stream = 0x10371FD0
    put(0x10A71F9C, scratch+0xb000)
    sounds = []
    live = {}

    def output(cpu, pc, size, context):
        sp = cpu.reg_read(SP)
        cleanup, result = 0, 0
        if pc == 0x100539B0:
            assert read(sp+4) == 0
            sounds.append(8192+80*cpu.reg_read(AX))
            cleanup, result = 4, 1  # No secondary audio mirror.
        elif pc == 0x1006BC80:
            assert read(sp+4) == 50
            sounds.append(cpu.reg_read(AX))
        else:
            index = (cpu.reg_read(CX)-movies)//16
            assert 0 <= index < 19
            if pc == 0x10029800:
                assert read(sp+4) == read(sp+8) == 1
                cleanup = 8
            elif pc == 0x100297B0:
                assert read(sp+4) == 1
                live[index] = 0
                cleanup = 4
            elif pc == 0x100298F0:
                result = int(bool(ended & (1 << index)))
            else:
                result = int(index in live)
        cpu.reg_write(AX, result)
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp+4+cleanup)

    for pc in (0x10029800, 0x100297B0, 0x100299A0, 0x100298F0, end+0x700, 0x100539B0, 0x1006BC80):
        u.hook_add(UC_HOOK_CODE, output, begin=pc, end=pc)
    commands, expected = [], []
    schedules = [
        {0: (1, 0)}, {0: (0x13, 0)}, {0: (0, 3)}, {0: (0, 0x11)},
        {0: (1, 0x11)}, {0: (0x13, 3)}, {0: (0, 1), 12: (3, 0)},
        {0: (0x11, 0), 45: (0, 0x13)}, {0: (1, 0), 77: (0x13, 0)},
    ]
    for limited, duration, schedule in product(range(2), (60, 180, 235), schedules):
        words = (1008275, 1524355, 477317, 1609867)
        u.mem_write(stream, struct.pack("<4I", *words))
        live.clear()
        u.mem_write(actor, bytes(156))
        put(actor, 0x1028E6D4)
        put(actor+100, array)
        put(actor+104, 19)
        put(actor+140, limited)
        put(actor+144, -1)
        put(actor+148, -1)
        commands.append(" ".join(map(str, (320, limited, *words))))
        for tick in range(320):
            sounds.clear()
            awards = schedule.get(tick, (0, 0))
            for side, medal in enumerate(awards):
                if medal & 1:
                    call(0x1014EA80, (actor, side), eax=(medal >> 4) & 1)
            ended = 0
            for i in live:
                length = duration if i in (0, 1, 4, 5, 8) else min(120, duration)
                if live[i]+1 == length:
                    ended |= 1 << i
            commands.append(f"{awards[0]} {awards[1]} {ended}")
            active = u.mem_read(actor+20,1)[0]
            call(0x1014F140, ecx=actor)
            if active:
                for i in list(live):
                    live[i] += 1
                    if ended & (1 << i):
                        del live[i]
            raw = u.mem_read(actor,156)
            mask = sum(raw[110+i] << i for i in range(19))
            kinds = struct.unpack_from("<ii",raw,144)
            expected.append([raw[20], raw[22], raw[152], *kinds, mask, read(actor+132),
                             sum(1 << i for i in live), *struct.unpack("<4I",u.mem_read(stream,16)),
                             *sounds])
    compare("--stage-combo", commands, expected)
    print(f"PASS {len(expected)} original combo updates, layer masks, cue IDs and RNG transitions")


if __name__ == "__main__":
    stage_end()
    combo_sequences()

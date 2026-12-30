"""Compare the stage's grade and impact callbacks with the supplied DLL.

The original selectors, coordinate math, actor cursor, queue and slot allocator
execute against scratch scene records. Only the display receivers are stubs.
"""

from itertools import product
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, chart, end, note, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_EIP, UC_X86_REG_FPCW


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def main():
    game, panel, queue, labels, effects, manager, table, movie = (
        scratch + 0x1000*i for i in range(2, 10)
    )
    actors = scratch + 0xa000
    entries = queue+0x100
    put(game+88, panel)
    put(panel+104, movie)
    put(panel+140, queue)
    put(panel+144, effects)
    put(panel+152, labels)
    put(queue+4, entries)
    put(queue+8, 512)
    put(0x124792A0, manager)
    put(movie, table)
    put(0x12477E28, 80)
    put(0x12477E2C, 1222)
    u.reg_write(UC_X86_REG_FPCW, 0x027f)
    for i in range(112):
        obj = actors+160*i
        put(obj, 0x1028E9F4 if i < 12 else 0x1028E914)
        put((labels if i < 12 else effects)+100+4*(i if i < 12 else i-12), obj)
    for i in range(13):
        free = movie+0x100+8*i
        put(manager+28+24*i, free)
        put(free, movie)
    for offset, size in ((16, 4), (20, 4), (28, 8), (68, 4)):
        put(table+offset, end+offset)
        u.mem_write(end+offset, b"\xc2" + struct.pack("<H", size))

    starts = []

    def receiver(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        starts.append((pc, cpu.reg_read(UC_X86_REG_ECX)))
        assert read(sp+4) == 1
        cpu.reg_write(UC_X86_REG_EIP, read(sp))
        cpu.reg_write(UC_X86_REG_ESP, sp + (12 if pc == 0x10029800 else 8))

    for pc in (0x10029800, 0x100297B0):
        u.hook_add(UC_HOOK_CODE, receiver, begin=pc, end=pc)
    commands, expected = [], []
    counts = [0]*5
    for left, right, upper, lower in ((0, 768, 0, 0), (11, 760, 89, 12), (16, 758, 268, 37)):
        for address, value in ((0x12477E20, left), (0x12477E24, right),
                               (0x12477E48, lower), (0x12477E4C, upper)):
            put(address, value)
        xs = [left-4, left, right, right+8]
        for split in (1, 2):
            center = left + split*(right-left)//3
            xs.extend((center-1, center, center+1))
        for side, top, kind, grade, x in product(range(2), range(2), range(5), range(5), xs):
            motion = (x+0.25, 671.375, 18.625 if side else -3.125, -22.875 if side else 6.75)
            put(chart+284, top)
            put(chart+288, kind)
            put(chart+328, side)
            put(note+100, x)
            u.mem_write(note+168, struct.pack("<4f", *motion))
            starts.clear()
            call(0x1015ED80, (note, grade), ecx=game)
            call(0x1015ECD0, (note, grade), ecx=game)
            label = read(entries)
            lane, column = divmod((label-actors)//160, 2)
            assert column == side and 0 <= lane < 6 and read(label+112) == grade
            assert read(label+120) == 30 and read(label+128) == grade
            assert read(queue+12) in (1, 2)
            impact = read(entries+4)
            assert len(starts) == (4 if impact else 2)
            if impact:
                counter = counts[grade]
                assert impact == actors+160*(12+2*(10*grade+counter)+side)
                counts[grade] = (counter+1) % 10
                assert read(effects+500+4*grade) == counts[grade]
                mx, my = struct.unpack("<ii", u.mem_read(impact+100, 8))
                expected.append([lane, read(impact+112), mx, my])
                call(0x10148A10, ecx=impact)
            else:
                expected.append([lane, -1, 0, 0])
            if not commands:
                for tick in range(1, 31):
                    call(0x101485A0, ecx=label)
                    assert read(label+120) == 30-tick
                    assert bool(read(label+20) & 255) == (tick < 30)
            call(0x101485D0, ecx=label)
            assert not read(manager+912)
            put(queue+12, 0)
            put(entries, 0)
            put(entries+4, 0)
            args = (left, right, upper, lower, side, top, kind, grade, x, *motion)
            commands.append(" ".join(map(str, args)))
    exe = ROOT / ".build" / ("rbstagesession.exe" if sys.platform == "win32" else "rbstagesession")
    rows = subprocess.check_output([exe, "--hit-effects"], input="\n".join(commands)+"\n", text=True)
    actual = [list(map(int, row.split())) for row in rows.splitlines()]
    assert len(actual) == len(expected)
    for command, want, got in zip(commands, expected, actual):
        if want != got:
            raise AssertionError((command, want, got))
    print(f"PASS {len(expected)} original grade lanes, impact movies and positions, 30 label ticks")

    # 10150670 only restarts the requested side when the display option
    # permits it. Keep the two original reset/play calls as receivers.
    damage, refs = movie+0x300, movie+0x400
    put(damage+100, refs)
    put(damage+104, 2)
    put(refs, movie+0x500)
    put(refs+4, movie+0x600)
    for option, side in product((0, 1), (0, 1)):
        put(damage+116, option)
        put(refs+8, side)
        starts.clear()
        call(0x10150670, (refs+8,), ecx=damage)
        target = read(refs+4*side)
        assert starts == ([] if side and option else [(0x10029800, target), (0x100297B0, target)])

    def label(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        assert bytes(cpu.mem_read(read(sp+4), 3)) == b"on\0"
        assert read(sp+8) == 1 and read(sp+12) == 1
        starts.append(cpu.reg_read(UC_X86_REG_ECX))
        cpu.reg_write(UC_X86_REG_EIP, read(sp))
        cpu.reg_write(UC_X86_REG_ESP, sp+16)

    u.hook_add(UC_HOOK_CODE, label, begin=0x100297F0, end=0x100297F0)
    put(panel+116, damage)
    put(damage+148, refs+16)
    put(damage+152, 1)
    put(refs+16, movie+0x700)
    put(panel+160, refs)
    put(panel+164, 2)
    starts.clear()
    call(0x10153630, esi=panel)
    assert starts == [read(refs+16), read(refs+4), read(refs)]
    print("PASS four damage gates and three ordered Big Bang label seeks")


if __name__ == "__main__":
    main()

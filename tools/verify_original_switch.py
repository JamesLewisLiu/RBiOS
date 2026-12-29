"""Compare manual Switch edges with the isolated, hash-checked MBR program.

Only the AFP label setter is observed at its call boundary. The original
point filter, pool, press/hold queries, dispatcher and segment changes run.
"""
from pathlib import Path
import struct
import subprocess
import sys

from original_score_fixture import GAME_ROOT, ROOT, call, chart, note, put, scratch, u, vtable
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_FPCW, UC_X86_REG_ESP, UC_X86_REG_EIP, UC_X86_REG_ECX


def read(addr):
    return struct.unpack('<i', u.mem_read(addr, 4))[0]


def byte(addr):
    return u.mem_read(addr, 1)[0]


pool, panel, body, head, extras, output = (scratch + i * 0x1000 for i in range(5, 11))
calls = []


def seek(cpu, address, size, data):
    sp = cpu.reg_read(UC_X86_REG_ESP)
    label = bytes(cpu.mem_read(read(sp + 4), 4)).split(b'\0')[0]
    assert label in (b'on', b'off') and read(sp + 8) == read(sp + 12) == 1
    calls.append((cpu.reg_read(UC_X86_REG_ECX), label == b'on'))
    cpu.reg_write(UC_X86_REG_ESP, sp + 16)
    cpu.reg_write(UC_X86_REG_EIP, read(sp))


def trace(count, samples):
    u.mem_write(note, bytes(448))
    u.mem_write(chart, bytes(416))
    u.mem_write(body, bytes(640))
    u.mem_write(head, bytes(128))
    u.mem_write(panel, bytes(1080))
    put(0x1247901C, panel)
    put(0x12479020, 0)
    put(0x12479018, -1)
    put(0x1036BF0C, 0x3F800000)
    u.mem_write(0x12477D72, b'\x01')
    put(panel + 212, pool)
    put(panel + 1064, 70)
    put(0x1249F85C, 80)
    put(0x1249F864, 1142)
    call(0x100A4C90)
    call(0x10060E50, eax=pool)
    call(0x1016ACA0, eax=0, args=(0,))
    for offset, value in [(0,vtable), (100,96), (104,1098), (160,chart), (216,-1),
                          (260,body), (264,head), (280,0x3F800000), (296,count*60), (300,9999), (312,6),
                          (364,-1), (372,-1), (384,990), (388,1206), (392,-9), (396,9), (400,-9)]:
        put(note + offset, value)
    u.mem_write(note + 417, b'\xff')
    for offset, value in [(288,4), (300,16), (320,60), (392,extras), (396,count)]:
        put(chart + offset, value)
    u.mem_write(chart + 357, b'\x01')
    put(vtable + 168, 0x101586B0)
    put(vtable + 188, 0x10158550)
    put(body + 616, count)
    movies = []
    for index in range(count + 1):
        obj = scratch + 0xB000 + index * 160
        movies.append(obj + 128)
        put(body + (112 + 4*index if index < count else 304), obj)
        put(obj + 116, obj + 120)
        put(obj + 120, movies[-1])
        put(extras + 28*index + 8, 1000*(index+1))
        put(extras + 28*index + 12, 1000)
    result = []
    last_seek = 0
    for tick, points in enumerate(samples, 60):
        calls.clear()
        put(panel + 220, len(points))
        u.mem_write(panel + 424, bytes(25))
        for j, xy in enumerate(points):
            u.mem_write(panel + 224 + 8*j, struct.pack('<ii', *xy))
        for pc in (0x10061A60, 0x100619D0, 0x10061E50, 0x10061810):
            call(pc, args=(panel,))
        put(note + 192, 60-tick)
        if tick > 60:
            # The final miss goes through the release fade before the
            # dispatcher sees +409. Dispatch the pending callback next tick.
            put(note + 144, tick-61)
            method = read(note + 128) or 0x1015A1A0
            assert method in (0x1015A1A0, 0x10159AF0)
            call(method, args=(0,), ecx=note)
        put(output, 6)
        put(output+4, -1)
        found = call(0x1016B940, edx=0, ecx=0, args=(note, output, output+4)) & 255
        if found:
            grade, reason = read(output), read(output+4)
            call(0x10159E10, ecx=note, args=(grade,output+4))
            if reason in (5,7,8):
                assert calls == [(m, bool(byte(body+313))) for m in movies]
                last_seek = tick
            else:
                assert not calls
            cursor = struct.unpack('<b', u.mem_read(note+417, 1))[0]
            result.append((tick, grade, reason, read(note+372), cursor, last_seek, byte(body+313)))
        u.mem_write(note + 411, b'\0')
        if byte(note + 376):
            break
    return result


def initialize():
    u.mem_map(0, 4096)
    u.reg_write(UC_X86_REG_FPCW, 0x027F)
    u.hook_add(UC_HOOK_CODE, seek, begin=0x100297F0, end=0x100297F0)


def verify_timings(native):
    # 101497D0 computes the judgment durations from original millisecond
    # fields. The body graphics have a separate rounding rule at 101569E0.
    rows = subprocess.check_output([str(native), '--timings', str(GAME_ROOT)],
                                   text=True, timeout=120).splitlines()
    segments = 0
    for line in rows:
        start, travel, count, *fields = map(int, line.split())
        assert len(fields) == count*3 and 0 < count <= 16
        put(chart + 316, start)
        put(chart + 320, travel)
        put(chart + 392, extras)
        put(chart + 396, count)
        for i in range(count):
            time, duration, expected = fields[3*i:3*i+3]
            put(extras + 28*i + 8, time)
            put(extras + 28*i + 12, duration)
            actual = call(0x101497D0, ebx=chart, edi=i)
            assert actual == expected, (segments, actual, expected)
            segments += 1
        assert call(0x101497D0, ebx=chart, edi=count) == 0
    assert len(rows) == 13602 and segments == 39062
    print(f'PASS {segments} original segment durations and {len(rows)} terminal indices')


def cases():
    for count in (3, 4):
        for offset in (-9, -5, -3, -1, 0, 1, 2, 4, 5, 9):
            # The first and last boundaries stay on time. Shift both
            # intermediate release and press edges to cover timing grades.
            yield count, [(60 <= t < 120+offset or 180+offset <= t < 240 or
                           (count == 4 and t >= 300)) for t in range(60, 331)]
    # Loss of contact, tolerance, recovery, missed press and a held
    # finger during the reverse segment.
    for gap in (1, 5, 6, 8, 12, 32, 50):
        yield 3, [((60 <= t < 120 and not 75 <= t < 75+gap) or 180 <= t < 240)
                  for t in range(60, 271)]
    yield 3, [False] * 211
    yield 3, [True] * 211
    yield 3, [t >= 180 for t in range(60, 271)]
    yield 3, [t < 120 or t >= 190 for t in range(60, 271)]


def main():
    initialize()
    native = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / '.build' / (
        'rbswitchsession.exe' if sys.platform == 'win32' else 'rbswitchsession')
    verify_timings(native)
    scenarios = list(cases())
    wire = ''.join(f"{n} {''.join('1' if down else '0' for down in samples)}\n"
                   for n, samples in scenarios)
    output = subprocess.check_output([str(native), '--trace', str(GAME_ROOT)],
                                     input=wire, text=True, timeout=180).splitlines()
    lines = iter(output)
    events = visible = repeated = 0
    for i, (n, samples) in enumerate(scenarios):
        expected = trace(n, [[(96, 1098)] if down else [] for down in samples])
        rows = [tuple(map(int, row.split())) for row in iter(lines.__next__, 'end')]
        assert len(rows) == len(expected), (i, rows, expected)
        last = None
        for j, (a, b) in enumerate(zip(rows, expected)):
            assert a[:5] == b[:5], (i, j, a, b)
            events += 1
            # The final judgment releases all movies before native presentation.
            if j+1 == len(rows):
                assert a[5:] == (-1, -1), (i, j, a)
                continue
            assert a[5:] == b[5:], (i, j, a, b)
            visible += 1
            if last and last[6] == b[6] and last[5] != b[5]:
                repeated += 1
            last = b
    assert next(lines, None) is None and repeated
    print(f'PASS {len(scenarios)} manual Switch sequences, {events} judgments, '
          f'{visible} active movie states and {repeated} repeated label seeks')


if __name__ == '__main__':
    main()

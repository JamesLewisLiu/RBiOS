"""Compare logical panel filtering and contact lifecycle with the isolated original DLL."""

import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

from original_score_fixture import ROOT, digest, end, put, rng, scratch, stack, u, word
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX,
    UC_X86_REG_ESI, UC_X86_REG_EDI, UC_X86_REG_EFLAGS, UC_X86_REG_EIP,
    UC_X86_REG_ESP, UC_X86_REG_FPCW,
)

manager, pool = scratch + 0x6000, scratch + 0x6800
commands, expected = [], []
frames = masks = marked = continued = 0


def call(address, *args, eax=0):
    sp = stack + 60000
    u.mem_write(sp, word(end) + b''.join(word(v) for v in args))
    u.reg_write(UC_X86_REG_ESP, sp)
    u.reg_write(UC_X86_REG_EFLAGS, 2)
    u.reg_write(UC_X86_REG_EAX, eax)
    for register in (UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_ESI, UC_X86_REG_EDI):
        u.reg_write(register, 0)
    u.emu_start(address, end, count=200000)
    assert u.reg_read(UC_X86_REG_EIP) == end, 'instruction limit reached'


def configure(distance, lower, middle, top=80, height=1142):
    put(manager + 1064, distance)
    put(0x1249F85C, top)
    put(0x1249F864, height)
    put(0x12477E34, lower)
    put(0x12477E44, middle)
    commands.append(f'C {distance} {top} {height} {lower} {middle}')


def reset(next_id):
    call(0x10060E50, eax=pool)
    put(0x12479020, next_id)
    commands.append(f'R {next_id}')


def prepare(points, filter_lines):
    global masks, marked
    put(manager + 220, len(points))
    u.mem_write(manager + 424, bytes(25))
    for j, point in enumerate(points):
        u.mem_write(manager + 224 + 8*j, struct.pack('<ii', *point))
    payload = str(len(points)) + ' ' + ' '.join(f'{x} {y}' for x, y in points)
    mask = 0
    if filter_lines:
        call(0x10061A60, manager)
        flags = u.mem_read(manager + 424, 25)
        assert not any(flags[len(points):]) and all(b <= 1 for b in flags)
        mask = sum(b << i for i, b in enumerate(flags))
        commands.append('M ' + payload)
        expected.append(str(mask))
        masks += 1
        marked += sum(flags)
    return payload, mask


def advance(points, filter_lines=True):
    global frames, continued
    payload, mask = prepare(points, filter_lines)
    call(0x100619D0, manager)
    call(0x10020540, eax=manager)
    call(0x10061E50, manager)
    call(0x10061810, manager)
    values = [struct.unpack('<i', u.mem_read(0x12479020, 4))[0]]
    filtered = {p for i, p in enumerate(points) if mask & (1 << i)}
    for i in range(15):
        record = bytes(u.mem_read(pool + 4 + 64*i, 64))
        if record[0] and record[32] == 2 and struct.unpack_from('<ii', record, 24) in filtered:
            continued += 1
        values.append(record[0])
        values.extend(struct.unpack_from('<12i', record, 4))
        values.extend(record[52:57])
        values.append(struct.unpack_from('<I', record, 60)[0])
    commands.append('F ' + payload)
    expected.append(' '.join(map(str, values)))
    frames += 1


def series(filter_lines):
    # Keep the existing 3,000 post-filter cases. Repeat the same inputs
    # with the original filter enabled at the stage matching distance.
    configure(70 if filter_lines else 2720, 1098 if filter_lines else 0, 871 if filter_lines else 0)
    for run in range(100):
        reset(2147483647 if run == 0 else run * 100)
        points = []
        for frame in range(30):
            for slot in range(15):
                if rng.randrange(12) == 0:
                    limit = rng.choice([-1., 0., 1., 20., 40., 100.])
                    sel, cap, blocked = (rng.randrange(2) for _ in range(3))
                    offset = pool + 4 + 64*slot
                    u.mem_write(offset + 60, struct.pack('<f', limit))
                    u.mem_write(offset + 53, bytes([sel, cap]))
                    u.mem_write(offset + 56, bytes([blocked]))
                    commands.append(f'L {slot} {limit} {sel} {cap} {blocked}')
            points = [(max(1, min(767, x+rng.randint(-40, 40))),
                       max(10, min(1350, y+rng.randint(-40, 40))))
                      for x, y in points if rng.randrange(5)]
            if rng.randrange(2):
                points.extend((rng.randrange(1, 768), rng.choice([40, 100, 1100, 1250]))
                              for _ in range(rng.randrange(6)))
            points = points[:25]
            if frame % 11 == 0:
                points = []
            if frame == 2:
                points = [(100, 1100), (100, 1101), (100, 1102), (101, 1100)]
            advance(points, filter_lines)


def boundary_cases():
    for lower, middle in ((1098, 871), (860, 755), (871, 871), (0, 871), (1098, -1)):
        configure(70, lower, middle)
        for line in (lower, middle):
            for near, outer in itertools.product((0, 1, 39, 40, 41), (0, 39, 40, 41, 99, 100, 101)):
                for sign in (-1, 1):
                    ys = (line + sign*near, line + sign*outer, line - sign*near)
                    for order in itertools.permutations(ys):
                        prepare([(30 + 50*i, y) for i, y in enumerate(order)], True)
    configure(70, 1098, 871)
    reset(0)
    advance([(200, 1148)])
    advance([(100, 1098), (200, 1148)])
    advance([(100, 1098), (201, 1149)])
    advance([(100, 1098), (271, 1149)])
    advance([])
    advance([])
    # The highest point bit is beyond the number of available slots.
    advance([(20*i+1, 1098 if i == 0 else 1198) for i in range(25)])
    advance([(20*i+1, 871 if i == 0 else 771) for i in range(25)])


def main():
    u.reg_write(UC_X86_REG_FPCW, 0x027f)
    put(manager + 212, pool)
    state = rng.getstate()
    series(False)
    rng.setstate(state)
    series(True)
    boundary_cases()
    assert continued and marked
    exe = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / '.build' / (
        'rbtouchinput.exe' if sys.platform == 'win32' else 'rbtouchinput')
    actual = subprocess.run([str(exe), '--batch'], input='\n'.join(commands) + '\n',
                            capture_output=True, text=True, check=True, timeout=60).stdout.splitlines()
    assert len(actual) == len(expected)
    for i, (a, b) in enumerate(zip(actual, expected)):
        assert a.strip() == b, f'row {i}\nport {a}\noriginal {b}'
    report = {
        'dll_sha256': digest, 'x87_control_word': '0x027f', 'passed': True,
        'frames': frames, 'mask_cases': masks, 'marked_points': marked,
        'continued_at_marked_positions': continued,
        'scope': '10061A60 masks and 100619D0, 10061E50, 10060FD0, 10061810, 10061770 contact records',
        'limitations': ['Logical point input. Hardware sampling, UIKit timing and physical device testing excluded.'],
    }
    (ROOT / '.build/touch-input-parity.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()

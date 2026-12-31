"""Compare native CLOCK snapshots and draws with isolated, pinned scene 52 code."""

import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys

AVS = 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91'
UP, DOWN, LEFT, RIGHT, ENTER, SERVICE, TEST = 1, 2, 4, 8, 16, 32, 64


def compare(root, executable):
    if not __debug__:
        raise RuntimeError('The pinned game fixture requires assertions')
    os.environ['RBIOS_GAME_ROOT'] = str(root)
    from original_score_fixture import call, end, pefile, put, scratch, u
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EDX as DX,
        UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP,
    )

    # AVS 255 is a self-contained conversion from 32-bit seconds to a calendar.
    # Copy just its position-independent instructions into the fixture.
    avs = (root / 'modules/libavs-win32.dll').read_bytes()
    if hashlib.sha256(avs).hexdigest() != AVS:
        raise ValueError('Unexpected AVS revision')
    calendar = end + 0x1000
    u.mem_write(calendar, pefile.PE(data=avs).get_data(0x19A10, 0x118))
    put(0x101896F0, calendar)
    u.mem_map(0, 4096)  # Constructor exception-chain slot.
    page, cabinet, font = scratch + 0x5000, scratch + 0x6000, scratch + 0x7000
    put(0x10A71078, cabinet)
    put(0x12477E90, font)
    commands, expected, labels, sprites, allocations = [], [], [], [], []
    saves, books, pops, samples = [], [], [], []
    counts = [0, 0]

    def read(addr):
        return int.from_bytes(u.mem_read(addr, 4), 'little')

    def string(addr):
        text, terminator, _ = bytes(u.mem_read(addr, 128)).partition(b'\0')
        assert terminator
        return text

    def hook(pc, fn, pop=0):
        def visit(uc, addr, size, ctx):
            sp = uc.reg_read(SP)
            result = fn(lambda i: read(sp + 4 * i))
            uc.reg_write(AX, (result or 0) & 0xffffffff)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, read(sp))
        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        allocations.append(a(1))
        assert len(allocations) <= 7 and a(1) in (20, 180, 72)
        return page + 256 * len(allocations)

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def copy(a):
        text = string(a(3))
        assert len(text) < a(2) == 64
        u.mem_write(a(1), text + b'\0')

    def milliseconds(a):
        assert a(1) == 0
        samples.append(now)
        u.reg_write(DX, now >> 32)
        return now

    def format_date(a):
        fmt = string(a(3))
        assert fmt == b'%04d-%02d-%02d(%s)' and a(2) == 256
        text = fmt % (a(4), a(5), a(6), string(a(7)))
        u.mem_write(a(1), text + b'\0')
        return len(text)

    def format_label(a):
        text = string(a(3))
        assert a(1) == 0x10A73710 and a(2) == 3000
        if text == b'%02d':
            text %= read(a(4))
        else:
            assert b'%' not in text
        u.mem_write(a(1), text + b'\0')
        return len(text)

    def label(a):
        assert a(1) == font and read(font) == 2
        r, g, b, alpha, x, y = struct.unpack('<4f2I', u.mem_read(font + 12, 24))
        color = int.from_bytes(bytes(int(v * 255) for v in (alpha, r, g, b)), 'big')
        labels.append(f'{x} {y} {color} {read(font + 4)} ' + string(0x10A73710).decode())

    def sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append(f'{a(2)} {a(3)} {a(5)} ' + string(a(1)).decode())

    def save(a):
        assert not saves and string(u.reg_read(CX)) == b'clock'
        assert u.reg_read(DX) == cabinet + 52 and a(1) == 8
        assert u.mem_read(cabinet + 52, 8) == u.mem_read(page + 148, 8)
        saves.append(read(cabinet + 56))
        return 1  # Successful in-memory capture only.

    def book(a):
        assert saves and (a(1), a(2)) == [(0, 1), (1, saves[0])][len(books)]
        books.append(a(1))

    def pop(a):
        assert a(1) == 0 and u.reg_read(CX) == page
        pops.append(read(page + 52))

    # Keep the original common prompt pass, button drawing and callback scheduler.
    # Supply merged masks at 100DCD80 and observe the external side effects.
    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    hook(0x100DCD80, lambda a: u.mem_write(0x12477D3C, struct.pack('<3I', *masks)))
    hook(0x1002F823, format_date)
    hook(0x1002F9B6, format_label)
    hook(0x10076060, label, 4)
    hook(0x1002AC30, sprite, 24)
    hook(0x10064760, save)
    hook(0x10068190, pop, 4)
    put(0x10189708, end + 0x2000)
    put(0x1018952C, end + 0x2100)
    hook(end + 0x2000, milliseconds)
    hook(end + 0x2100, book)
    for pc in (0x101856A0, 0x101856D0, 0x10185890, 0x101858E0, 0x10185910):
        call(pc)
    now = 951782399999
    masks = (0, 0, 0)
    callback = 0

    def reset(offset=0, flags=0):
        nonlocal callback
        commands.append(f'R {offset} {flags}')
        for collection in allocations, saves, books, pops, samples:
            collection.clear()
        u.mem_write(page, bytes(4096))
        u.mem_write(cabinet + 52, struct.pack('<Ii', flags, offset))
        assert call(0x100DB1A0, eax=page) == page and read(page) == 0x10290CEC
        assert call(0x100DB210, (0,), ecx=page) & 255
        callback = read(page + 128)
        assert allocations == [20] + [180] * 5 + [72] and read(callback) == page
        assert read(callback + 8) == 0x100DA940

    def step(key=0, repeat=False):
        nonlocal masks
        assert not pops
        # 100DCD80 preserves panel repeats alongside the first enabled touch.
        enabled = {0x10367554: 15, 0x10367564: 15, 0x10367540: 19, 0x1036766C: 28}
        touch = key & enabled[read(page + 84)]
        assert not (touch & (touch - 1))
        active = touch | (key & (SERVICE | TEST))
        pressed = touch or (key & SERVICE) or (key & TEST)
        masks = (0 if repeat else pressed, active, active)
        commands.append(f'F {now} {0 if repeat else key} {key} {key}')
        labels.clear()
        sprites.clear()
        call(0x100DB070, (0, 0), ecx=page)
        call(0x100DB0C0, ecx=page)
        state = [len(pops), len(saves), len(books), len(samples)]
        state.extend(read(page + i) for i in (52, 92, 96, 132, 136, 140, 144, 148, 152))
        state.extend(read(callback + i) for i in (8, 16, 32, 40, 44, 52, 56))
        state.extend((u.mem_read(callback + 48, 1)[0], read(cabinet + 52), read(cabinet + 56)))
        counts[0] += len(labels)
        counts[1] += len(sprites)
        expected.append('|'.join([' '.join(map(str, state)), *labels, *sprites]))

    reset(32400)
    for key in [0, LEFT, UP, RIGHT, RIGHT | TEST, UP | SERVICE, DOWN | SERVICE,
                TEST, TEST, TEST, TEST, TEST, UP, UP, UP]:
        step(key)
    for offset in (-43200, -1, 0, 43200):
        reset(offset, 1)
        for now in (0, 999, 1000, 3599999, 951782399999, 951782400000,
                    4107542400000, 4294967295999, 4294967296000):
            step()
        for key in (RIGHT, DOWN, UP, RIGHT, DOWN, UP, RIGHT, DOWN, SERVICE, RIGHT):
            step(key, repeat=True)
    # Cover the AVS date range, including the post-2100 leap rule, and
    # exercise field wrapping independently at both sides of 59:59.
    reset()
    for day in range(0, 49711, 109):
        now = day * 86400000
        step()
    for minute in (0, 1, 58, 59):
        for second in (0, 1, 58, 59):
            now = 951782400000 + (minute * 60 + second) * 1000
            reset()
            for key in (LEFT, UP, DOWN, DOWN, UP, LEFT, UP, DOWN, DOWN, UP):
                step(key)
    for touch in (UP, DOWN, LEFT, RIGHT, ENTER):
        for panel in (TEST, SERVICE, TEST | SERVICE):
            reset()
            for key in (RIGHT, RIGHT, RIGHT, touch | panel):
                step(key)
    now = 1700000000999
    for keys, writes in (
        ([UP, ENTER], 0),
        ([DOWN, SERVICE], 1),
        ([LEFT, UP, RIGHT, UP, ENTER, 0, SERVICE], 0),
        ([LEFT, UP, RIGHT, UP, ENTER, 0, TEST, ENTER], 1),
        ([LEFT, UP, RIGHT, UP, ENTER, 0, RIGHT | SERVICE, LEFT, RIGHT, SERVICE], 1),
        ([LEFT, UP, DOWN, RIGHT, UP, ENTER], 0),
        ([TEST, SERVICE, TEST, TEST, TEST, SERVICE], 1),
    ):
        reset(-3600, 0x56341200)
        for key in keys:
            step(key)
        for _ in range(130):
            now += 17
            if pops:
                break
            step()
        assert len(pops) == 1 and len(saves) == writes and len(books) == 2 * writes

    actual = subprocess.check_output(
        [executable, '--batch', root / 'modules/reflecbeat.dll'],
        input='\n'.join(commands) + '\n', text=True, timeout=30,
    ).splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for frame, (original, native) in enumerate(zip(expected, actual), 1):
        if original != native:
            raise AssertionError(f'Frame {frame}\noriginal {original!r}\nnative   {native!r}')
    print(f'PASS CLOCK {len(actual)} frames, {counts[0]} labels, {counts[1]} sprites')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-root', type=Path, required=True)
    parser.add_argument('--executable', type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    exe = args.executable.resolve(strict=True)
    if exe.is_relative_to(root) or not exe.is_file() or exe.suffix.lower() == '.dll':
        raise ValueError('Use a native test executable outside the original game directory')
    compare(root, exe)

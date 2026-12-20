"""Exercise TEST main callbacks with isolated scheduling and capture presentation commands."""

import argparse
import hashlib
import json
import random
import struct
import subprocess
import sys
from pathlib import Path

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'


def compare(executable, module, raw):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EIP as IP,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_EDX as DX,
        UC_X86_REG_FPCW,
    )

    image = pefile.PE(data=raw).get_memory_mapped_image()
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    u.mem_map(0x50000000, 0x100000)
    stack, end = 0x50060000, 0x50070000
    cabinet, log, keys, font = 0x50005000, 0x50006000, 0x50007000, 0x50008000
    stub = end + 16

    def put(addr, value):
        u.mem_write(addr, struct.pack('<I', value & 0xFFFFFFFF))

    def word(addr):
        return struct.unpack('<I', u.mem_read(addr, 4))[0]

    def byte(addr):
        return u.mem_read(addr, 1)[0]

    def text(addr):
        return bytes(u.mem_read(addr, 128)).split(b'\0')[0]

    def call(pc, *args):
        u.reg_write(SP, stack)
        u.reg_write(UC_X86_REG_FPCW, 0x27F)
        for i, arg in enumerate((end, *args)):
            put(stack + 4 * i, arg)
        try:
            u.emu_start(pc, end, count=100000)
        except Exception as exc:
            raise RuntimeError(f'TEST {pc:08x} stopped at {u.reg_read(IP):08x}') from exc
        assert u.reg_read(IP) == end, hex(u.reg_read(IP))
        return u.reg_read(AX)

    def hook(pc, handler, pop=0, iat=False):
        nonlocal stub
        if iat:
            put(pc, stub)
            pc = stub
            stub += 16

        def visit(uc, pc, n, ctx):
            sp = uc.reg_read(SP)
            value = handler(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, (value or 0) & 0xFFFFFFFF)
            uc.reg_write(IP, word(sp))
            uc.reg_write(SP, sp + 4 + pop)

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def alloc(a):
        nonlocal pool
        assert a(1) in (20, 180, 304)
        p = pool
        pool += (a(1) + 15) & ~15
        u.mem_write(p, bytes(a(1)))
        blocks.append((p, a(1)))
        return p

    def cp(a):
        v = text(a(3))
        assert len(v) < a(2) == 64
        u.mem_write(a(1), v + b'\0')

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def clock(a):
        calls.append('T')
        assert a(1) == 1
        value = seconds * 1000 + 999
        u.reg_write(DX, value >> 32)
        return value

    def book(a):
        nonlocal total
        if a(1) == 11:
            assert a(2) == 4
            calls.append('V')
            return total
        if a(1) == 12:
            assert a(2) == 2
            total = a(3)
            calls.append('U')
            return 0
        assert a(1) == 5
        calls.append('B')

    def store(a):
        assert text(u.reg_read(CX)) == b'book' and u.reg_read(DX) == cabinet + 244 and a(1) == 4
        calls.append('W')
        return 1

    def no_log(a):
        assert calls[-1] == 'W' and u.reg_read(CX) == log
        declined.append(True)
        return 0

    def clear_pending(a):
        assert text(a(1)) == b'/eacoin/reset' and not word(cabinet + 4) and declined == [True]
        calls.append('R')
        return reset

    def progress(a):
        assert a(1) in (0, 1) and u.reg_read(CX) == scene + 212
        calls.append('+' if a(1) else '-')
        u.mem_write(scene + 225, bytes([a(1)]))

    def request(a):
        assert u.reg_read(CX) == scene and a(2) == a(3) == 0
        decision[:] = [1, a(1)]
        return 0

    def leave(a):
        assert u.reg_read(CX) == scene and a(1) == 0
        decision[:] = [2, 0]
        return 0

    def print_line(a):
        assert word(font) == 2 and word(font + 4) in (0, 1) and not word(font + 8)
        color = struct.unpack('<4f', u.mem_read(font + 12, 16))
        packed = sum(int(255 * v) << shift for v, shift in zip(color, (16, 8, 0, 24), strict=True))
        label = text(a(3))
        assert b'%' not in label
        labels.append(struct.pack('<5I', a(1), a(2), packed, word(font + 4), len(label)) + label)

    def sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        name = text(a(1))
        sprites.append(struct.pack('<4I', a(2), a(3), a(5), len(name)) + name)

    def flags(mode, block):
        put(cabinet + 60, mode)
        u.mem_write(0x12477CCC, bytes((block & 1, (block >> 1) & 1, (block >> 2) & 1)))
        u.mem_write(0x12476DFA, bytes([block >> 3]))

    def show(pc, *args):
        u.reg_write(CX, scene)
        return call(pc, *args)

    put(0x10A71078, cabinet)
    put(0x10A7107C, log)
    put(log, log + 32)
    put(0x10A74358, keys)
    put(0x12477E90, font)
    hook(0x1002F35D, alloc)
    hook(0x100307FE, cp)
    hook(0x10033A90, clear)
    hook(0x10189708, clock, iat=True)
    hook(0x1018952C, book, iat=True)
    hook(0x10064760, store)
    hook(log + 32 + 48, no_log, iat=True)
    hook(0x10189580, clear_pending, iat=True)
    hook(0x10189588, lambda a: calls.append('A') or -15, iat=True)
    hook(0x10189584, lambda a: calls.append('S') or status, iat=True)
    hook(0x10136E40, lambda a: calls.append('+') or 1, 4)
    hook(0x10136D80, progress, 4)
    hook(0x101373B0, lambda a: 0)
    hook(0x10068250, request, 12)
    hook(0x10068190, leave, 4)
    hook(0x10076870, print_line)
    hook(0x1002AC30, sprite, 24)
    hook(0x10020FE0, lambda a: released.append(u.reg_read(CX)), 4)
    for pc in (0x10185670, 0x101856A0, 0x101856D0, 0x101865B0, 0x101865E0, 0x10186610):
        call(pc)
    commands = []
    expected = []
    initializations = frames = resumes = children = exits = event_exits = 0
    rng = random.Random(0x100D5830)
    for region in range(4):
        for case in range(6):
            pool = 0x50020000
            blocks = []
            calls = []
            declined = []
            released = []
            total = 71
            reset = [-15, 0][case % 2]
            mode = case % 3
            blocked = (case % 2) if not region else 0
            previous = [0, 91, 0xFFFFFFF0][case % 3]
            seconds = [71, 143, 2][case % 3]
            put(0x12478FF0, region)
            put(0x12478EEC, previous)
            put(cabinet + 4, 1)
            put(cabinet + 244, 0x12345678)
            flags(mode, blocked)
            scene = call(0x10002280)
            assert word(scene) == 0x10291204 and word(scene + 40) == blocks[1][0]
            assert show(0x100D5AF0, 0) & 255
            assert [size for _, size in blocks] == [304, 20] + [180] * 5
            assert word(scene + 128) == scene and word(scene + 136) == 0x100D5710
            assert word(scene + 200) == (16 if region else 18) and not word(scene + 204)
            assert not byte(0x10A57F53) and not word(cabinet + 4)
            table = word(0x12477D68)
            count = word(scene + 200)
            n = 96
            commands.append(f'{region} {mode} {blocked} {n} {previous} {seconds} {reset}')
            expected.append(
                ' '.join(
                    map(str, [''.join(calls), word(0x12478EEC), total, word(cabinet + 244), reset, count])
                )
            )
            initializations += 1
            for t in range(n):
                status = 1 if t < case % 4 else [0, -15, -22, 2, -128, 0][case]
                resume = t in (17, 49, 76)
                if resume:
                    mode = rng.randrange(3)
                    blocked = rng.randrange(16) if not region else 0
                flags(mode, blocked)
                if t < 3:
                    h = (0x8000, 0x8000, 0x8000)
                    v = (0, 0, 0)
                elif t < 10:
                    h = (0, 0, 0)
                    v = [(0, 1, 1), (0, 1, 1), (16, 16, 0), (0, 0, 2), (16, 16, 0), (0, 0, 2), (16, 16, 0)][
                        t - 3
                    ]
                else:
                    h = tuple(rng.choice((0, 0x4000, 0x8000, 0xC000)) for _ in range(3))
                    v = tuple(rng.choice((0, 0, 0, 1, 2, 4, 8, 16, 31)) for _ in range(3))
                for i in range(3):
                    put(keys + 8 + 4 * i, h[i])
                for i, (button, _) in enumerate(blocks[2:]):
                    assert word(scene + 108 + 4 * i) == button
                    for j, offset in enumerate((93, 92, 94)):
                        u.mem_write(button + offset, bytes([((v[j] >> i) & 1) * byte(button + 12)]))
                calls.clear()
                decision = [0, 0]
                labels = []
                sprites = []
                show(0x100D5830, int(resume), 0)
                show(0x100D5920)
                assert len(sprites) == 3 and len(labels) >= count + 5
                fingerprint = hashlib.md5(b''.join(labels + sprites), usedforsecurity=False).hexdigest()
                commands.append(' '.join(map(str, [status, int(resume), blocked, mode, *h, *v])))
                output = [
                    ''.join(calls) or '.',
                    word(scene + 52),
                    word(scene + 136),
                    word(scene + 160),
                    word(scene + 144),
                    word(scene + 180),
                    word(scene + 184),
                    word(scene + 232),
                    byte(scene + 225),
                    word(scene + 204),
                    word(0x12477D3C),
                    word(0x12477D40),
                    word(0x12477D44),
                    *decision,
                    word(cabinet + 4),
                    word(table + 12 * (count - 2) + 8),
                    word(table + 12 * (count - 1) + 8),
                    fingerprint,
                ]
                expected.append(' '.join(map(str, output)))
                frames += 1
                resumes += int(resume)
                children += int(decision[0] == 1)
                exits += int(decision[0] == 2)
                event_exits += int(decision[0] == 2 and word(cabinet + 4) != 0)
            show(0x100D5770)
            assert byte(0x10A57F53) == 1 and released == [b for b, n in blocks[2:]]
            assert not any(u.mem_read(scene + 108, 20))
    actual = subprocess.check_output(
        [executable, '--reference', module], input='\n'.join(commands) + '\n', text=True, timeout=30
    ).splitlines()
    for i, (source, native) in enumerate(zip(expected, actual, strict=True)):
        if source != native:
            raise AssertionError(f'TEST reference at {i}: {source} != {native}')
    assert children and exits and event_exits
    return dict(
        owners=initializations,
        frames=frames,
        resumes=resumes,
        children=children,
        exits=exits,
        event_exits=event_exits,
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to(root / f) for f in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    module = root / 'modules/reflecbeat.dll'
    raw = module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    counts = compare(args.executable, module, raw)

    # A separate run uses mounted files, the real AVS task/slot owners, GDI
    # and BM2D. The C++ entry does not accept a backup path in this mode.
    def snapshot():
        return {
            p: hashlib.sha256(p.read_bytes()).digest()
            for sub in ('dev/nvram', 'prop')
            for p in (root / sub).rglob('*')
            if p.is_file() and not p.is_symlink()
        }

    before = snapshot()
    try:
        totals = subprocess.check_output([args.executable, '--mounted', root], text=True, timeout=90)
    finally:
        if snapshot() != before:
            raise RuntimeError('Mounted cabinet changed in read-only TEST comparison')
    frames, sprites, vertices = map(int, totals.split())
    assert (frames, sprites, vertices) == (8, 24, 13248)
    counts.update(
        mounted_frames=frames,
        mounted_sprites=sprites,
        mounted_vertices=vertices,
        unchanged_cabinet_files=len(before),
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(
            dict(
                status='passed',
                game_sha256=GAME,
                **counts,
                limits='Original constructor, TEST init/update/draw and exit with CRT, clock, EA3, write, progress, rendering and transition boundaries isolated. Separate mounted test of the native owner uses local service fixtures, original tables and graphics. No cabinet writes, subscene dispatch, server or physical device.',
            ),
            f,
            indent=2,
        )
        f.write('\n')
    print('PASS original TEST main lifetimes and display batches', counts)


if __name__ == '__main__':
    main()

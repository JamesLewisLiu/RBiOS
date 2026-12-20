"""Compare scene mail, TEST parent and live main-page passes in isolated test memory."""

import argparse
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
EMPTY = 0x7FFFFFFF


def compare(executable, module, raw):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX,
        UC_X86_REG_EBX as BX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_EDX as DX,
        UC_X86_REG_EDI as DI,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EIP as IP,
        UC_X86_REG_FPCW,
    )

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    image = pefile.PE(data=raw).get_memory_mapped_image()
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    u.mem_map(0x40000000, 0x200000)
    cabinet, log, keys, font = 0x40001000, 0x40002000, 0x40003000, 0x40004000
    account, render, display, timer = 0x40005000, 0x40006000, 0x40007000, 0x40008000
    stack, end, proc = 0x40040000, 0x40050000, 0x40080000
    stub = end + 16
    commands, expected = [], []
    order, labels, sprites = [], [], []
    rng = random.Random(0x1006A340)

    def words(p, n):
        return struct.unpack(f'<{n}I', u.mem_read(p, 4 * n))

    def word(p):
        return words(p, 1)[0]

    def byte(p):
        return u.mem_read(p, 1)[0]

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def call(pc, *args):
        u.reg_write(SP, stack)
        u.reg_write(UC_X86_REG_FPCW, 0x27F)
        for i, value in enumerate((end, *args)):
            put(stack + 4 * i, value)
        try:
            u.emu_start(pc, end, count=1000000)
        except Exception as exc:
            raise RuntimeError(f'{pc:08x} stopped at {u.reg_read(IP):08x}') from exc
        assert u.reg_read(IP) == end, hex(u.reg_read(IP))
        return u.reg_read(AX)

    def hook(pc, f, pop=0, iat=False):
        nonlocal stub
        if iat:
            put(pc, stub)
            pc = stub
            stub += 16

        def visit(uc, pc, n, ctx):
            sp = uc.reg_read(SP)
            result = f(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, (result or 0) & 0xFFFFFFFF)
            uc.reg_write(IP, word(sp))
            uc.reg_write(SP, sp + 4 + pop)

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        nonlocal pool
        n = a(1)
        ptr = pool
        pool += (n + 15) & ~15
        assert n in (4, 8, 16, 20, 24, 48, 56, 180, 192, 256, 304) and pool < 0x40180000
        u.mem_write(ptr, bytes(n))
        return ptr

    def fill(a):
        assert a(3) < 0x10000
        if a(3):
            u.mem_write(a(1), bytes([a(2) & 255]) * a(3))
        return a(1)

    def copy(a):
        text = bytes(u.mem_read(a(3), 64)).split(b'\0', 1)[0]
        assert len(text) < a(2) == 64
        u.mem_write(a(1), text + b'\0')
        return a(1)

    def clock(a):
        assert a(1) == 1
        u.reg_write(DX, 0)
        return 5000

    def save(a):
        assert (
            bytes(u.mem_read(u.reg_read(CX), 5)) == b'book\0'
            and u.reg_read(DX) == cabinet + 244
            and a(1) == 4
        )
        order.append('W')
        return 0

    def label(a):
        color = struct.unpack('<4f', u.mem_read(font + 12, 16))
        labels.append((a(2), color == (1.0, 0.0, 0.0, 1.0)))

    def progress(a):
        assert a(1) in (0, 1)
        u.mem_write(u.reg_read(CX) + 13, bytes([a(1)]))

    def read_status(a):
        order.append('S')
        return status

    # Only the outer service boundaries are controlled. In particular neither
    # the scene callbacks nor any transition or router function is replaced.
    for addr in (0x1002F35D, 0x1002F218):
        hook(addr, allocate)
    for addr in (0x1002F337, 0x1002F427, 0x1003005B):
        hook(addr, lambda a: 0)
    hook(0x10033A90, fill)
    hook(0x100307FE, copy)
    hook(0x10090650, lambda a: order.append('D'))  # compared separately with all 89 game allocations
    hook(0x1007C100, lambda a: order.append('N'))
    hook(0x10096490, lambda a: timer)
    hook(0x1018930C, lambda a: order.append('T') or 73, iat=True)
    hook(0x10189708, clock, iat=True)
    hook(0x1018952C, lambda a: 0, iat=True)
    hook(0x10064760, save)
    hook(log + 32 + 48, lambda a: order.append('L'), iat=True)
    hook(0x10189580, lambda a: -15, iat=True)
    hook(0x10189588, lambda a: order.append('A') or -15, iat=True)
    hook(0x10189584, read_status, iat=True)
    hook(0x10136E40, lambda a: 1, 4)
    hook(0x10136D80, progress, 4)
    hook(0x101373B0, lambda a: 0)
    hook(0x10076870, label)
    hook(0x1002AC30, lambda a: sprites.append(a(5)), 24)
    hook(0x10020FE0, lambda a: order.append('F'), 4)
    for pc in (0x10185670, 0x101856A0, 0x101856D0, 0x101865B0, 0x101865E0, 0x10186610):
        call(pc)
    for addr, ptr in (
        (0x10A71078, cabinet),
        (0x10A7107C, log),
        (log, log + 32),
        (0x10A74358, keys),
        (0x12477E90, font),
        (0x10A7105C, account),
        (0x10A57DD8, render),
        (0x12476A0C, display),
    ):
        put(addr, ptr)

    def fresh(region):
        nonlocal pool, head, mail, outgoing, incoming
        pool = 0x40100000
        order.clear()
        u.mem_write(render, b'\x71' * 760)
        u.mem_write(cabinet, bytes(340))
        put(cabinet + 60, 1)
        put(0x12478FF0, region)
        put(0x12478EEC, 0)
        put(0x102AEDE4, EMPTY)
        put(0x102AEDE8, EMPTY)
        put(0x12477CCC, 0)
        u.mem_write(0x12476DFA, b'\0')
        u.reg_write(DI, proc)
        assert call(0x1006A670) == proc
        head = word(word(word(proc + 8) + 20) + 12)
        mail = word(proc + 16)
        outgoing = word(word(word(mail + 4) + 4) + 12)
        incoming = word(word(word(mail + 8) + 4) + 12)
        assert call(0x1006A1A0, proc, 3) & 255
        assert word(word(head + 12)) == 0x1028CE34
        return word(head + 12)

    def emit(row):
        expected.append(' '.join(map(str, row)))

    def snap():
        rows = [head + 16 * j for j in range(16) if word(head + 16 * j + 4)]
        result = [
            word(0x102AEDE4),
            word(0x102AEDE8),
            len(rows),
            word(cabinet + 4),
            order.count('W'),
            order.count('A'),
            order.count('S'),
            *words(render + 736, 6),
        ]
        for r in rows:
            owner = word(r + 12)
            seq = word(owner + 40)
            result.extend(
                [
                    (r - head) // 16,
                    word(r),
                    word(r + 4),
                    byte(r + 8),
                    word(owner),
                    word(owner + 12),
                    byte(owner + 16),
                    word(owner + 20),
                    word(seq),
                    byte(seq + 4),
                    *words(seq + 8, 3),
                ]
            )
            if word(r) == 3:
                result.extend(words(owner + 44, 3))
        emit([*result, *words(outgoing, 48), *words(incoming, 48)])

    def step():
        u.reg_write(BX, proc)
        call(0x10069CB0)

    def finish():
        u.reg_write(BX, proc)
        call(0x10069920)
        u.reg_write(AX, proc)
        call(0x1006A340)

    def post(kind, target, value):
        u.reg_write(CX, mail)
        return call(0x100687D0, target, kind, value) & 255

    pool = head = mail = outgoing = incoming = status = 0
    lives = frames = pages = events = 0
    for region in range(4):
        for waits in (0, 1, 3, 6):
            for event in (False, True):
                fresh(region)
                # Exit only through real +60 page update and enabled buttons.
                touches = [0] * (3 + waits) + [1] * (1 + int(event)) + [16, 0]
                commands.append(f'life {region} {len(touches)}')
                for frame, mask in enumerate(touches):
                    status = 1 if frame < 2 + waits else (0 if event else -15)
                    commands.append(f'{status} {mask}')
                    if frame > 2 and word(head + 16 + 4):
                        page = word(head + 16 + 12)
                        for j in range(5):
                            button = word(page + 108 + 4 * j)
                            value = ((mask >> j) & 1) * byte(button + 12)
                            u.mem_write(button + 92, bytes([value]) * 3)
                    labels.clear()
                    sprites.clear()
                    step()
                    snap()
                    call(0x100699F0, proc)
                    selected = next((y for y, red in labels if red), -1)
                    emit([len(labels), len(sprites), selected])
                    snap()
                    if sprites:
                        pages += 1
                    finish()
                    snap()
                    frames += 1
                assert (
                    order[:3] == ['D', 'N', 'T']
                    and word(timer) == 20
                    and word(timer + 20) == word(timer + 28) == 73
                )
                assert order.count('W') == order.count('L') == 1 and order.count('F') == 5, order
                assert word(cabinet + 4) == event and not word(head + 4) and not word(head + 20)
                assert word(render + 736) == 0xFFFFFFFF
                lives += 1
                events += int(event)

    routes = posts = 0
    for n in range(256):
        fresh(0)
        step()
        call(0x100699F0, proc)
        messages = []
        for i in range(1 + n % 23):
            kind = rng.choice([0, 1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11])
            target = rng.choice([3, 3, 3, 101, 102, EMPTY, 0xFFFFFFFF, 0xFFFFFFFE])
            messages.append((kind, target, rng.getrandbits(32)))
        if n % 8 == 0:
            messages.insert(0, (10, 0xFFFFFFFF, 0))
        commands.append(f'route {len(messages)}')
        commands.extend(' '.join(map(str, m)) for m in messages)
        expected.append(''.join(str(post(*m)) for m in messages))
        finish()
        snap()
        routes += 1
        posts += len(messages)

    # Give +60 controlled child results, including the 67 -> 38 loop,
    # without claiming execution of an unbound child.
    parent_cases = 0
    parent = fresh(0)
    step()
    call(0x100699F0, proc)
    finish()
    for phase in range(5):
        for last in (38, 67, 44, EMPTY):
            for result in (0, 38, 67, EMPTY):
                argument = rng.getrandbits(32)
                seq = word(parent + 40)
                put(seq + 8, 2)
                put(seq + 12, 0)
                put(parent + 44, phase)
                put(parent + 48, last)
                put(parent + 52, argument)
                u.mem_write(outgoing, struct.pack('<III', 0, EMPTY, 0) * 16)
                u.reg_write(CX, parent)
                call(0x1006ABF0, 1, result)
                commands.append(f'parent {phase} {last} {result} {argument}')
                emit([*words(parent + 44, 3), word(seq + 12), *words(outgoing, 48)])
                parent_cases += 1

    packets = 0
    for mode, pc in enumerate((0x10068350, 0x10068250, 0x10068190, 0x100680C0), 1):
        parent = fresh(0)
        step()
        call(0x100699F0, proc)
        finish()
        for fill_count in range(17):
            for target in (38, 47, 0xFFFFFFFF, 0xFFFFFFFE, 0x80000000, EMPTY):
                for flags in (0, 1):
                    arg = rng.getrandbits(32)
                    source = EMPTY if flags else 47
                    seq = word(parent + 40)
                    put(seq + 8, source)
                    put(seq + 12, 47)
                    put(seq + 16, 36)
                    u.mem_write(outgoing, struct.pack('<III', 0, EMPTY, 0) * 16)
                    for i in range(fill_count):
                        assert post(6, 9, i)
                    args = [(target, arg), (target, arg, flags), (arg,), (target, arg)][mode - 1]
                    u.reg_write(CX, parent)
                    accepted = call(pc, *args) & 255
                    commands.append(f'packet {mode} {target} {arg} {flags} {fill_count} {source}')
                    emit([accepted, *words(seq + 8, 3), *words(0x10371FB4, 6), *words(outgoing, 48)])
                    packets += 1
    actual = subprocess.check_output(
        [executable, '--reference', module], text=True, input='\n'.join(commands) + '\n', timeout=60
    ).splitlines()
    for i, (left, right) in enumerate(zip(expected, actual, strict=True)):
        if left != right:
            diff = [(k, a, b) for k, (a, b) in enumerate(zip(left.split(), right.split())) if a != b]
            raise AssertionError(f'Snapshot {i}: {diff[:6]}, original {left[:118]}, native {right[:118]}')
    return dict(
        lifetimes=lives,
        frames=frames,
        pages=pages,
        event_exits=events,
        route_cases=routes,
        parent_cases=parent_cases,
        posts=posts,
        transition_cases=packets,
        snapshots=len(actual),
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for k in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + k, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((root / k).resolve()) for k in ('data', 'dev', 'modules', 'prop')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    module = root / 'modules/reflecbeat.dll'
    raw = module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    counts = compare(args.executable, module, raw)

    def snapshot():
        return {
            p: hashlib.sha256(p.read_bytes()).digest()
            for d in ('dev/nvram', 'prop')
            for p in (root / d).rglob('*')
            if p.is_file() and not p.is_symlink()
        }

    before = snapshot()
    try:
        totals = subprocess.check_output([args.executable, '--mounted', root], text=True, timeout=90)
    finally:
        if before != snapshot():
            raise RuntimeError('Original cabinet files changed')
    frames, empty, buttons, vertices = map(int, totals.split())
    assert (frames, empty, buttons) == (12, 6, 18) and vertices > 0
    counts.update(
        mounted_frames=frames,
        empty_frames=empty,
        mounted_sprites=buttons,
        mounted_vertices=vertices,
        unchanged_cabinet_files=len(before),
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(
            dict(
                status='passed',
                game_sha256=GAME,
                **counts,
                limits='Isolated TEST root, original process and page callbacks. Controlled data, network, clock, EA3, file and rendering boundaries. Separate native read-only asset integration; no boot admission, subpages, remote or hardware claims.',
            ),
            f,
            indent=2,
        )
        f.write('\n')
    print('PASS original scene mail, TEST parent and page lifetime', counts)


if __name__ == '__main__':
    main()

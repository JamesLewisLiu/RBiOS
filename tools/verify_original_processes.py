"""Isolate the CApp tail, game process registration and clock instructions. No device or OS calls."""

import argparse
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'


def compare(args, module, raw):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EIP as IP,
        UC_X86_REG_ESI as SI,
        UC_X86_REG_FPCW,
    )

    native = subprocess.check_output(
        [args.executable, '--inspect', module], text=True, timeout=30
    ).splitlines()
    image = pefile.PE(data=raw).get_memory_mapped_image()
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    u.mem_map(0x40000000, 0x200000)
    stack = 0x40040000
    end = 0x40050000
    app = 0x40060000
    status = 0x12479858
    pool = 0x40100000
    stub = end + 16
    source = []
    allocations = []
    trace = []
    logs = []
    hardware = 0
    counter = 0
    frequency = 1000000000
    initial = 0

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def text(p):
        return bytes(u.mem_read(p, 128)).split(b'\0', 1)[0]

    def segment(pc, until):
        u.reg_write(UC_X86_REG_FPCW, 0x27F)
        try:
            u.emu_start(pc, until, count=3000000)
        except Exception as e:
            raise RuntimeError('Process oracle stopped at ' + hex(u.reg_read(IP))) from e
        assert u.reg_read(IP) == until, hex(u.reg_read(IP))
        return u.reg_read(AX)

    def call(pc, *args):
        u.reg_write(SP, stack)
        put(stack, end)
        for i, arg in enumerate(args):
            put(stack + 4 * (i + 1), arg)
        return segment(pc, end)

    def hook(p, fn, pop=0, iat=False):
        nonlocal stub
        if iat:
            put(p, stub)
            p = stub
            stub += 16

        def cb(uc, pc, size, ctx):
            sp = uc.reg_read(SP)
            a = lambda i: get(sp + 4 * i)
            v = fn(a)
            uc.reg_write(AX, (v or 0) & 0xFFFFFFFF)
            uc.reg_write(IP, a(0))
            uc.reg_write(SP, sp + 4 + pop)

        u.hook_add(UC_HOOK_CODE, cb, begin=p, end=p)

    def allocate(a):
        nonlocal pool
        n = a(1)
        p = pool
        pool += (n + 15) & ~15
        assert 0 < n < 0x10000 and pool < 0x40200000
        allocations.append((p, n))
        return p

    def fill(a):
        assert a(3) < 0x100000
        if a(3):
            u.mem_write(a(1), bytes([a(2) & 255]) * a(3))
        return a(1)

    def fmt(a):
        assert a(3) == 0x10272C4C and not text(a(3)) and a(2) == 512
        u.mem_write(a(1), bytes(2))
        return 0

    def label(a):
        b = text(a(3)) % a(4)
        assert len(b) < a(2)
        u.mem_write(a(1), b + b'\0')
        return len(b)

    def io(a):
        nonlocal hardware
        hardware += 1
        return 0

    def sample(a):
        u.mem_write(a(1), struct.pack('<Q', counter))
        return 1

    def rate(a):
        u.mem_write(a(1), struct.pack('<Q', frequency))
        return 1

    for pc in (0x1002F35D, 0x1002F218):
        hook(pc, allocate)
    for pc in (0x1002F337, 0x1002F427, 0x1003005B):
        hook(pc, lambda a: 0)
    hook(0x10033A90, fill)
    hook(0x100316CB, fmt)
    hook(0x10001040, label)
    hook(0x10065320, lambda a: trace.append(text(a(1))))
    hook(0x10189770, lambda a: logs.append((357, text(a(1)), text(a(2)))), 0, True)
    hook(0x1018976C, lambda a: logs.append((356, text(a(1)), text(a(2)))), 0, True)
    hook(0x1018979C, io, 0, True)
    hook(0x101891E0, rate, 4, True)
    hook(0x101891F8, sample, 4, True)
    hook(0x1018930C, lambda a: initial, 0, True)

    def record(data):
        source.append(f'{len(data)} ' + hashlib.md5(data, usedforsecurity=False).hexdigest())

    # The two white globals are not constructed at the same point in the CRT.
    for pc in (0x10184B90, 0x10184B70, 0x10188060, 0x10188090):
        call(pc)
    record(u.mem_read(status, 11192))
    for layer in (0, 5, 0xFFFFFFFF):
        for off, value in ((4, layer), (28, 1), (28, 0), (28, 1)):
            u.reg_write(CX, status)
            assert (call(get(get(status) + off), value) & 255) == (value if off == 28 else 1)
            record(u.mem_read(status, 11192))
    record(u.mem_read(0x1036C438, 74 * 12))
    u.mem_write(0x12478F00, b'\xaa' * 240)
    put(0x1249F5D8, 0xFFFF)
    u.reg_write(SI, app)
    u.reg_write(SP, stack)
    assert segment(0x1016A46F, 0x1016A5CE) & 255 == 1
    assert trace == [b'[11]Boot/ErrorStatus', b'[12]Boot/Process', b'[13]Boot', b'[14]Boot']
    assert logs == [(357, b'app', b'LOG_INFO test\n'), (356, b'app', b'LOG_WARNING test\n')]
    assert hardware == 1 and not get(0x1249F5D8) and not any(u.mem_read(0x12478F00, 240))
    assert bytes(u.mem_read(0x12478EF8, 8)) == struct.pack('<Q', frequency)
    u.reg_write(SI, app)
    segment(0x1016A6AA, 0x1016A6B8)
    assert u.mem_read(app + 149, 1) == b'\x01'
    assert len(allocations) == 39 and get(app + 128) == allocations[0][0]
    blocks = [bytearray(u.mem_read(addr, n)) for addr, n in allocations]

    # Validate every original binding before replacing the pointer by the
    # native (allocation id, byte offset) pair. End iterators are one-past.
    def link(i, at, k, offset=0):
        assert get(allocations[i][0] + at) == allocations[k][0] + offset, (i, at, k, offset)
        struct.pack_into('<I', blocks[i], at, ((k + 1) << 16) | offset)

    def vector(k, n):
        link(k, 0, k + 1)
        link(k + 1, 0, k)
        link(k, 12, k + 2)
        link(k, 16, k + 2, n)
        link(k, 20, k + 2, n)

    for i, n in enumerate([1, 2, 27, 28]):
        link(0, 4 + 4 * i, n)
    for i in range(8):
        k = 3 + i * 3
        link(2, 4 + i * 4, k)
        vector(k, 256)
        for j in range(16):
            # Upper bytes of the flag follow an uninitialized stack byte in
            # the source copy. Only the low byte is a field.
            blocks[k + 2][j * 16 + 9 : j * 16 + 12] = bytes(3)
    for i in range(2):
        k = 29 + i * 4
        link(28, 4 + 4 * i, k)
        link(k, 4, k + 1)
        vector(k + 1, 192)
    link(17, 12, 37)
    for i, k in enumerate([0, 27, 28, 0, 38]):
        link(37, 24 + i * 4, k)
    for block in blocks:
        record(block)
    assert len(source) == len(native)
    for i, (a, b) in enumerate(zip(source, native, strict=True)):
        if a != b:
            raise AssertionError(f'Process image mismatch at index {i}: {a} != {b}')
    # Run the original list validator on synthetic, bounded data. Never call
    # any fixture factory. The supplied image was not modified on disk.
    rng = random.Random(0x1016A46F)
    commands = []
    validations = []
    samples = []
    test_list = 0x40070000
    rows_ptr = 0x40071000
    put(test_list + 4, rows_ptr)
    for n in range(360):
        count = rng.randrange(1, 81)
        rows = [[i, (rng.randrange(1 << 24) << 8) | rng.randrange(9), 0x10001120] for i in range(count)]
        rng.shuffle(rows)
        i = rng.randrange(count)
        if n % 6 == 1:
            rows[i][1] = rng.randrange(9, 256)
        if n % 6 == 2:
            rows[i][2] = 0
        if n % 6 == 3:
            rows[i][0] = rows[(i + 1) % count][0]
        if n % 6 == 4:
            rows = [row for row in rows if row[0]]
        if n % 6 == 5:
            rows[i][0] = 0x7FFFFFFF
        u.mem_write(rows_ptr, b''.join(struct.pack('<III', *r) for r in rows) + struct.pack('<I', 0x7FFFFFFF))
        u.reg_write(AX, test_list)
        validations.append(call(0x10069010) & 255)
        commands.append('table ' + ' '.join(str(v) for v in [len(rows), *[v for r in rows for v in r]]))
    for n in range(100):
        frequency = [10000000, 1000000000, 0x100000003, 0xFFFFFFFF][n % 4]
        initial = 0xFFFFFFF8 if n % 2 == 0 else rng.randrange(1 << 32)
        ticks = [rng.randrange(1 << 64) for i in range(1 + n)]
        u.mem_write(0x12478EE8, bytes(24 + 240))
        u.mem_write(0x12478EF8, struct.pack('<Q', frequency))
        counter = ticks[0]
        u.reg_write(SP, stack)
        put(stack + 4, app)
        segment(0x10169D00, 0x10169D53)
        for counter in ticks[1:]:
            call(0x10067CB0)
        samples.append(
            (
                get(0x10A7104C),
                struct.unpack('<Q', u.mem_read(0x12478EF0, 8))[0],
                get(0x12478EE8),
                struct.unpack('<30d', u.mem_read(0x12478F00, 240)),
            )
        )
        commands.append('counter ' + ' '.join(map(str, [frequency, initial, len(ticks), *ticks])))
    actual = subprocess.check_output(
        [args.executable, '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=30
    ).splitlines()
    assert len(actual) == len(commands) and list(map(int, actual[: len(validations)])) == validations
    for expected, line in zip(samples, actual[len(validations) :], strict=True):
        fields = line.split()
        assert tuple(map(int, fields[:3])) == expected[:3]
        assert tuple(map(float, fields[3:])) == expected[3]
    return dict(
        error_images=13,
        error_bytes=11192,
        registrations=74,
        allocations=len(blocks),
        allocated_bytes=sum(map(len, blocks)),
        validator_cases=len(validations),
        valid=sum(validations),
        counter_cases=len(samples),
        counter_samples=sum(range(1, 101)),
        markers=len(trace),
        log_calls=len(logs),
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'executable', 'dependencies', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to(root / k) for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    module = root / 'modules/reflecbeat.dll'
    raw = module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    counts = compare(args, module, raw)
    report = dict(
        status='passed',
        game_sha256=GAME,
        **counts,
        limits='Original instruction checks for status, the dispatcher, CBootScene construction, caller flags and the clock through the first message poll. Isolated CRT/heap, diagnostic log, clock and unavailable I/O calls. No physical cabinet or complete scene tick.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original process images, boot tail and frame timing', counts)


if __name__ == '__main__':
    main()

"""Isolate CApp boot, process registration, cold scene passes and timing. No device or OS calls."""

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
        UC_X86_REG_EBX as BX,
        UC_X86_REG_EDI as DI,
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
        assert 0 < n <= 163840 and pool < 0x40200000
        allocations.append((p, n))
        return p

    def fill(a):
        assert a(3) < 0x100000
        if a(3):
            u.mem_write(a(1), bytes([a(2) & 255]) * a(3))
        return a(1)

    def wide(ptr):
        data = bytes(u.mem_read(ptr, 1024))
        end = next(k for k in range(0, len(data), 2) if data[k : k + 2] == bytes(2))
        return data[:end]

    def fmt(a):
        assert a(3) in (0x10272C4C, 0x124A8070) and a(2) == 512
        source = wide(a(3))
        assert b'%\0' not in source
        u.mem_write(a(1), source + bytes(2))
        return len(source) // 2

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
    # Continue with the same admission and original slot. The task hook only
    # records the requested entry/stack/priority. It does not run a worker.
    native_frames = subprocess.check_output(
        [args.executable, '--frames', module], text=True, timeout=30
    ).splitlines()
    source.clear()
    proc, scene = allocations[0][0], allocations[37][0]
    font = 0x40096000
    tasks, commands_seen, layers, parameters, directory, prints = [], [], [], [], [], []

    def copy_path(a):
        path = text(a(3))
        assert a(2) == 512 and path == b'/e_drive/up'
        u.mem_write(a(1), path + b'\0')

    def version(a):
        s = text(a(3)) % tuple(text(a(k)) for k in range(4, 9))
        assert len(s) == 20 and a(2) == 21
        u.mem_write(a(1), s + b'\0')
        return len(s)

    def submit(a):
        fmt = text(a(3))
        s = fmt % tuple(text(a(k + 4)) for k in range(fmt.count(b'%s')))
        assert get(font) == 2
        rgba = struct.unpack('<4f', u.mem_read(font + 12, 16))
        color = sum(
            round(channel * 255) << shift for channel, shift in zip(rgba, [16, 8, 0, 24], strict=True)
        )
        prints.append(struct.pack('<4I', a(1), a(2), color, len(s)) + s)

    hook(0x100307FE, copy_path)
    hook(0x10189704, lambda a: directory.append(('remove', text(a(1)))) or -1, iat=True)
    hook(0x10189700, lambda a: directory.append(('open', text(a(1)))) or 55, iat=True)
    hook(0x101896FC, lambda a: directory.append(('close', a(1))), iat=True)
    hook(0x101896A8, lambda a: tasks.append(tuple(a(k) for k in range(1, 5))) or 120 + len(tasks), iat=True)
    hook(0x10189544, lambda a: commands_seen.append((a(1), a(2))), iat=True)
    hook(0x10189430, lambda a: layers.append(a(1)) or 0x10000000 + len(layers), iat=True)
    hook(0x1018944C, lambda a: 0, iat=True)
    hook(0x10189460, lambda a: parameters.append((a(1), get(a(2)), a(3))), iat=True)
    for pc in (0x1002D8C0, 0x1002B360, 0x1002D990):
        hook(pc, lambda a: 0, 4)
    hook(0x10024520, allocate)
    hook(0x1002F823, version)
    for pc in (0x10076810, 0x10076870):
        hook(pc, submit)
    for pc in (0x10184D70, 0x10187940, 0x10187910, 0x101878E0, 0x101878B0):
        call(pc)
    put(0x12477E90, font)
    u.mem_write(font + 12, struct.pack('<4f', 1, 1, 1, 1))
    # Only the isolated data image gets the selected launcher version.
    u.mem_write(0x102AEDD6, b'2019121100\0')
    for frame in range(6):
        prints.clear()
        u.reg_write(BX, proc)
        if frame < 5:
            call(0x10069CB0)
            call(0x100699F0, proc)
            u.reg_write(BX, proc)
            call(0x10069920)
            u.reg_write(AX, proc)
            call(0x1006A340)
            assert len(prints) == 30 and sum(len(line) - 16 for line in prints) == 169
            record(b''.join(prints))
        else:
            u.reg_write(SP, stack)
            put(stack, end)
            segment(0x10069CB0, 0x1005CD40)
        assert [n for _, n in allocations[39:]] == [72, 1076, 4, 122880, 163840]
        assert get(scene + 44) == allocations[39][0] and get(allocations[39][0]) == scene
        assert get(scene + 704) == frame + 1
        # Compare all mutable owner fields, including cursor, dispatch flags,
        # mailbox sender, hidden primitive data, callback and seven checks.
        for k in (2, 17, 28, 37, 38, 39):
            addr, n = allocations[k]
            data = bytearray(u.mem_read(addr, n))

            def normalized(at, target):
                assert get(addr + at) == allocations[target][0], (k, at, target)
                struct.pack_into('<I', data, at, (target + 1) << 16)

            if k == 2:
                for i in range(8):
                    normalized(4 + i * 4, 3 + i * 3)
            if k == 17:
                normalized(12, 37)
                for j in range(16):
                    data[j * 16 + 9 : j * 16 + 12] = bytes(3)
            if k == 28:
                normalized(4, 29)
                normalized(8, 33)
            if k == 37:
                for i, target in enumerate([0, 27, 28, 0, 38, 39]):
                    normalized(24 + 4 * i, target)
                for i in range(2):
                    for offset in (48, 56):
                        at = 684 + offset + 32 * i
                        assert get(addr + at) == allocations[42 + i][0]
                        struct.pack_into('<I', data, at, i + 1)
            if k == 39:
                normalized(0, 37)
            record(data)
        record(u.mem_read(0x12497AF8, 7 * 268))
    assert tasks == [(0x100A0140, allocations[40][0], 8192, 2)]
    assert commands_seen == [(3, 0), (4, 0)] and layers == [3, 1], (commands_seen, layers)
    assert directory == [('remove', b'/e_drive/up'), ('open', b'/e_drive/up'), ('close', 55)]
    assert parameters == [(0x10000001, 0, 8), (0x10000002, 0, 8)] * 5, parameters
    for i, (original, actual) in enumerate(zip(source, native_frames, strict=True)):
        if original != actual:
            raise AssertionError(f'Boot frame record mismatch at {i}: {original} != {actual}')
    frame_records = len(source)
    source.clear()
    # The sixth update was suspended at 1005CD40. Complete it, then run the
    # real worker with an absent factory mount between displays six and seven.
    # The independent device comparison checks the negative USB return.
    native_error = subprocess.check_output(
        [args.executable, '--device', module], text=True, timeout=30
    ).splitlines()
    put(0x40098000, 0x40098100)
    u.mem_write(0x40098100, b'fs\0')
    put(0x10A57DD8, 0x40099000)
    put(0x10A71078, 0x40099800)
    blank = bytes(u.mem_read(status, 11192))
    delays, joins, panels = [], [], []
    hook(0x10189774, lambda a: 0x40098000, iat=True)
    hook(0x10189778, lambda a: -1, iat=True)
    hook(0x10189758, lambda a: delays.append(a(1)), iat=True)
    hook(0x10189364, lambda a: -1, iat=True)
    hook(0x101896A4, lambda a: joins.append(('join', a(1), a(2))), iat=True)
    hook(0x101896A0, lambda a: joins.append(('destroy', a(1))), iat=True)

    def number(a):
        template = text(a(3))
        assert template.endswith(b'%04d') and a(4) == 0 and a(2) == 256
        v = template % a(4)
        u.mem_write(a(1), v + b'\0')
        return len(v)

    def plain(a):
        v = text(a(3))
        assert b'%' not in v and len(v) < a(2)
        u.mem_write(a(1), v + b'\0')
        return len(v)

    def convert(a):
        assert a(1) == 3 and a(2) == 0
        v = (text(a(3)).decode('cp932') + '\0').encode('utf-16le')
        if a(5):
            assert len(v) == 2 * a(6)
            u.mem_write(a(5), v)
        return len(v) // 2

    def name(a):
        # Small-string storage for the eleven-byte panel key.
        ptr = u.reg_read(CX)
        raw = text(a(1))
        assert len(raw) == a(2) == 11
        u.mem_write(ptr + 4, raw + b'\0')
        put(ptr + 20, len(raw))
        put(ptr + 24, 15)
        return ptr

    def sprite(a):
        assert a(4) == 0x3F800000 and a(6) == 0
        key = text(a(1))
        panels.append(struct.pack('<4I', a(2), a(3), a(5), len(key)) + key)

    def wide_label(a):
        assert a(3) == 2 and a(4) == a(5) == 0
        value = wide(a(6)).decode('utf-16le').encode('cp932')
        assert struct.unpack('<4f', u.mem_read(u.reg_read(DI), 16)) == (1.0, 1.0, 1.0, 1.0)
        prints.append(struct.pack('<4I', a(1), a(2), 0xFFFFFFFF, len(value)) + value)

    hook(0x10189730, number, iat=True)
    hook(0x1002F9B6, plain)
    hook(0x101891EC, convert, 24, True)
    hook(0x10003E30, name, 8)
    hook(0x1002AC30, sprite, 24)
    hook(0x100765F0, wide_label)
    device_batches = 0
    for tick in range(6, 75):
        prints.clear()
        panels.clear()
        if tick == 6:
            segment(0x1005CD40, end)
        else:
            u.reg_write(BX, proc)
            call(0x10069CB0)
        call(0x100699F0, proc)
        u.reg_write(BX, proc)
        call(0x10069920)
        u.reg_write(AX, proc)
        call(0x1006A340)
        if tick == 6:
            assert tasks[-1] == (0x1005C5E0, 0, 4096, 3)
        assert len(prints) == (33 if tick >= 72 else 30) and len(panels) == int(tick >= 72)
        record(b''.join(prints + panels))
        record(u.mem_read(get(scene + 44) + 4, 68))
        record(u.mem_read(0x12497AF8, 7 * 268))
        record(u.mem_read(status, 11192))
        device_batches += 1
        if tick == 6:
            assert call(0x1005C5E0) == 0
    assert delays == [16, 16, 16] and joins == [('join', 122, 0), ('destroy', 122)]
    # Drive the other cabinet language independently using the same vtable.
    prints.clear()
    panels.clear()
    put(0x40099800 + 12, 1)
    u.mem_write(status, blank)
    u.reg_write(CX, status)
    call(get(get(status) + 64))
    u.reg_write(CX, status)
    call(get(get(status) + 56), 0x3F800000)
    assert len(prints) == 3 and len(panels) == 1
    record(b''.join(prints + panels))
    record(u.mem_read(status, 11192))
    for i, (original, actual) in enumerate(zip(source, native_error, strict=True)):
        if original != actual:
            raise AssertionError(f'Device scene record {i}: {original} != {actual}')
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
        boot_passes=6,
        boot_displays=5,
        frame_records=frame_records,
        print_calls=150,
        primitive_submissions=len(parameters),
        task_requests=len(tasks),
        device_frame_records=len(source),
        device_batches=device_batches,
        error_languages=2,
        deadline_commands=len(commands_seen),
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
        limits='Original owner state, cold boot and USB error dispatch under deterministic task scheduling. Isolated CRT, heap, log, directory, unavailable USB, EA3 commands, sprite and font submission boundaries. No physical cabinet execution.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original process images, boot tail and frame timing', counts)


if __name__ == '__main__':
    main()

"""Pair the MBR cabinet callbacks with the original AVS property and calendar operations."""

import argparse
import hashlib
import itertools
import random
import json
from pathlib import Path
import struct
import subprocess
import sys


def packed(name):
    alphabet = '0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz'
    bits = ''.join(f'{alphabet.index(c):06b}' for c in name)
    bits += '0' * (-len(bits) % 8)
    return bytes([len(name)]) + int(bits, 2).to_bytes(len(bits) // 8, 'big')


def fixture(children):
    # KBin fixture limited to groups, s32, byte strings and binary leaves.
    header = bytearray()
    data = bytearray()

    def emit(tag, kind, content):
        header.append(kind)
        header.extend(packed(tag))
        if kind == 1:
            for item in content:
                emit(*item)
        elif kind == 6:
            data.extend(struct.pack('>i', content))
        else:
            data.extend(struct.pack('>I', len(content)))
            data.extend(content)
            data.extend(bytes(-len(content) % 4))
        header.append(254)

    emit('cabinet', 1, children)
    header.append(255)
    header.extend(bytes(-len(header) % 4))
    return b'\xa0\x42\x80\x7f' + struct.pack('>I', len(header)) + header + struct.pack('>I', len(data)) + data


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / k).resolve())
        for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a new report outside original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_ECX as ECX,
        UC_X86_REG_EIP as EIP,
        UC_X86_REG_EDI as EDI,
        UC_X86_REG_ESI as ESI,
        UC_X86_REG_ESP as ESP,
        UC_X86_REG_EDX as EDX,
        UC_X86_REG_EAX as EAX,
    )
    import pefile

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    hashes = {
        'reflecbeat.dll': 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8',
        'libavs-win32.dll': 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91',
    }
    avs = 0x18000000
    for base, (name, digest) in zip((0x10000000, avs), hashes.items()):
        raw = (args.game_root / 'modules' / name).read_bytes()
        assert hashlib.sha256(raw).hexdigest() == digest
        pe = pefile.PE(data=raw)
        image = pe.get_memory_mapped_image(ImageBase=base)
        u.mem_map(base, (len(image) + 4095) & ~4095)
        u.mem_write(base, image)
        if base == avs:
            exports = {s.ordinal: base + s.address for s in pe.DIRECTORY_ENTRY_EXPORT.symbols}
    u.mem_map(0x60000000, 0x100000)
    stack = 0x60090000
    owner = 0x60020000
    end = 0x600A0000
    work = 0x60030000

    def get(ptr):
        return struct.unpack('<I', u.mem_read(ptr, 4))[0]

    def put(ptr, v):
        u.mem_write(ptr, struct.pack('<I', v & 0xFFFFFFFF))

    def name(ptr):
        return bytes(u.mem_read(ptr, 64)).split(b'\0', 1)[0].decode()

    fields = [
        ('game', 20, 32),
        ('clock', 52, 8),
        ('coin', 60, 16),
        ('vcoin', 76, 116),
        ('tax', 192, 8),
        ('sound', 200, 12),
        ('net', 248, 32),
        ('eco', 280, 60),
        ('book', 244, 4),
    ]
    # Original imports run against the relocated, hash-checked AVS image.
    for iat, ordinal in [
        (0x10189754, 127),
        (0x10189738, 128),
        (0x10189750, 131),
        (0x1018974C, 137),
        (0x101896D0, 144),
        (0x10189744, 145),
        (0x10189694, 149),
        (0x10189748, 158),
        (0x10189614, 161),
        (0x101895E8, 165),
        (0x101896E8, 257),
        (0x101896E4, 258),
    ]:
        put(iat, exports[ordinal])
    hooks = {
        0x100645D0: 'load',
        0x1002F218: 'new',
        0x1002F427: 'delete',
        0x10033A90: 'zero',
        exports[127]: 'create',
        exports[145]: 'node',
        avs + 0x6A60: 'wopen',
        avs + 0x67C0: 'write',
        avs + 0x69E0: 'wclose',
        0x100959B0: 'log-save',
    }
    for i, (iat, op) in enumerate(
        [
            (0x10189768, 'open'),
            (0x10189760, 'read'),
            (0x1018975C, 'close'),
            (0x1018952C, 'book'),
            (0x10189708, 'time'),
            (0x10189528, 'facility'),
            (0x10189580, 'reload'),
            (0x101896D4, 'log-load'),
            (0x10189720, 'string'),
            (0x10189770, 'info'),
        ]
    ):
        a = end + 16 * (i + 1)
        put(iat, a)
        hooks[a] = op
    for k in (355, 356, 357, 358, 359):
        hooks[exports[k]] = 'info'

    def hook(uc, addr, size, unused):
        nonlocal current, pos, ticks, queries, index, part, closed, log_failed
        op = hooks[addr]
        sp = uc.reg_read(ESP)
        arg = lambda i: get(sp + i * 4)
        v = 0
        if op == 'load':
            key = name(uc.reg_read(EDI))
            offset = uc.reg_read(ECX) - owner
            n = arg(1)
            assert fields[index] == (key, offset, n)
            trace.append(f'R{index}')
            current = inputs[index]
            pos = 0
            index += 1
            return
        elif op == 'new':
            assert arg(1) == 10240
            v = work
        elif op == 'delete':
            assert arg(1) == work
        elif op == 'zero':
            assert arg(2) == 0 and arg(3) < 0x10000
            v = arg(1)
            uc.mem_write(v, bytes(arg(3)))
        elif op == 'open':
            assert name(arg(1)) == f'/dev/nvram/rb_{fields[index-1][0]}.xml' and arg(2) == 1 and arg(3) == 420
            v = 91 if current else 0x80070002
        elif op == 'read':
            assert arg(1) == 91
            chunk = current[pos : pos + arg(3)]
            pos += len(chunk)
            v = len(chunk)
            if chunk:
                uc.mem_write(arg(2), chunk)
        elif op == 'close':
            assert arg(1) == 91
            closed += 1
        elif op == 'time':
            assert arg(1) == 1
            trace.append('T')
            ms = now + ticks
            ticks += 1
            v = ms & 0xFFFFFFFF
            uc.reg_write(EDX, ms >> 32)
        elif op == 'book':
            cmd = arg(1)
            assert cmd in (0, 1, 2, 4)
            trace.append(f'B{cmd}:{arg(2) if cmd!=4 else 0}:{arg(3) if cmd==2 else 0}')
        elif op == 'facility':
            assert arg(1) == 10 and not arg(2) and arg(4) == 128
            queries += 1
            v = 0xFFFFFFFF
            if year:
                u.mem_write(arg(3), struct.pack('<64h', year, len(days), *days, *([0] * (62 - len(days)))))
                v = 128
        elif op == 'create':
            if arg(1) != 23:
                return
            assert arg(3) == 1024
            part = 0
            trace.append('P0')
            if failure != 0:
                return
        elif op == 'node':
            part += 1
            trace.append(f'P{part}')
            assert arg(3) == [3, 5, 5, 3][part - 1]
            if part != failure:
                return
        elif op == 'wopen':
            assert name(arg(1)) == '/dev/nvram/eacoin.xml' and arg(2) == 50 and arg(3) == 420
            trace.append('W')
            v = 99
        elif op == 'write':
            assert arg(1) == 99 and arg(3) <= 1024
            output.extend(uc.mem_read(arg(2), arg(3)))
            v = arg(3)
        elif op == 'wclose':
            assert arg(1) == 99
        elif op == 'reload':
            assert name(arg(1)) == '/eacoin/reload_opt'
            trace.append('L')
            v = 0xFFFFFFF1
        elif op == 'log-load':
            assert name(arg(1)) == '/dev/nvram/rb_clog.xml' and arg(2) == 17 and arg(4) == 0x20000
            v = log_property
        elif op == 'log-save':
            log_failed = True
        elif op == 'string':
            assert arg(3) == 17 and not name(arg(2))
            uc.mem_write(arg(1), b'\0')
        elif op != 'info':
            raise AssertionError(op)
        uc.reg_write(EAX, v)
        uc.reg_write(EIP, get(sp))
        uc.reg_write(ESP, sp + 4)

    for a in hooks:
        u.hook_add(UC_HOOK_CODE, hook, begin=a, end=a)

    def call(address, *args):
        u.reg_write(ESP, stack)
        put(stack, end)
        for i, arg in enumerate(args, 1):
            put(stack + 4 * i, arg)
        u.reg_write(ECX, owner)
        u.reg_write(ESI, owner)
        try:
            u.emu_start(address, end, count=3000000)
        except Exception as exc:
            raise AssertionError(
                f'case {len(commands)}, entry {address:08x}, PC {u.reg_read(EIP):08x}, calls {trace[-6:]}'
            ) from exc
        assert u.reg_read(EIP) == end
        return u.reg_read(EAX)

    commands = []
    expected = []
    trace = []
    inputs = []
    output = bytearray()
    current = b''
    ticks = queries = index = pos = closed = part = log_property = 0
    log_failed = False

    def settings(region, records, ms=1700000000999, offset=0, cal=0, holidays=(), fail=-1):
        nonlocal inputs, now, ticks, queries, index, closed, year, days, failure
        inputs = records
        now = ms
        year = cal
        days = holidays
        failure = fail
        ticks = queries = index = closed = 0
        trace.clear()
        output.clear()
        put(avs + 0x7B650, offset)
        put(0x12478FF0, region)
        put(0x10A71078, owner)
        u.mem_write(owner, bytes(340))
        u.mem_write(0x12477D56, b'\0')
        call(0x10012350)
        call(0x10095240)
        assert index == 9 and ticks == 2 and closed == sum(map(bool, inputs)) and trace[-1] == 'L'
        commands.append(
            ' '.join(
                map(
                    str,
                    [
                        'S',
                        region,
                        now,
                        offset,
                        year,
                        len(days),
                        failure,
                        *days,
                        *(v.hex() if v else '-' for v in inputs),
                    ],
                )
            )
        )
        expected.append(
            ' '.join(
                map(
                    str,
                    [
                        u.mem_read(owner + 4, 336).hex(),
                        get(0x12478EEC),
                        get(0x1249B6FC),
                        get(0x1249B700),
                        u.mem_read(0x12477D56, 1)[0],
                        queries,
                        output.hex() or '-',
                        *trace,
                    ],
                )
            )
        )

    def play_log(payload):
        nonlocal log_property, current, pos, log_failed
        log_property = 0
        current = payload
        pos = 0
        log_failed = False
        if payload:
            log_property = call(exports[127], 17, work, 0x20000)
            assert log_property and call(exports[131], log_property, 0, end + 32, 91) < 0x80000000
        u.mem_write(owner, bytes(2812))
        put(owner, 0x102934E0)
        call(0x10095B50)
        commands.append('L ' + (payload.hex() or '-'))
        expected.append(f'{int(not log_failed)} {int(log_failed)} ' + u.mem_read(owner + 4, 2808).hex())

    year = now = failure = 0
    days = []

    def records(rows, mask=511):
        return [
            (
                fixture([(key, 10, struct.pack('<' + 'I' * len(row), *(n & 0xFFFFFFFF for n in row)))])
                if mask >> i & 1
                else b''
            )
            for i, (row, (key, _, _)) in enumerate(zip(rows, fields, strict=True))
        ]

    default = [
        [1, 0, 3, 4, 2, 0, 1380, 3],
        [1, 3600],
        [0, 1, 2, 3],
        [100, 1, 1, 20, 10, 420, 660] * 3 + [0, 1, 2, 0, 1, 2, 0, 1],
        [2, 1],
        [10, 15, 17],
        [1, 2, 3, 4, 5, 6, 7, 8],
        [0, 1440] * 4 + [0] * 7,
        [1],
    ]
    # Synthetic records, then the four version-bound, non-player cabinet
    # inputs. Send bytes only through stdin; report counts, never fields.
    mounted = [b''] * 9
    for i in (0, 2, 6, 8):
        file = args.game_root / 'dev/nvram' / ('rb_' + fields[i][0] + '.xml')
        assert file.resolve().is_relative_to(args.game_root.resolve()) and not file.is_symlink()
        mounted[i] = file.read_bytes()
        assert mounted[i][:1] == b'\xa0'
    settings(0, mounted)
    for fail in range(5):
        settings(0, records(default), fail=fail)
    # Exhaust both sides of every boundary in normal and overnight windows,
    # including the 05:00 business day and the EA3 holiday selector.
    start_calendar = len(commands)
    for date, zone, (begin, finish), m in itertools.product(
        (1704153600, 1704240000),
        (-28800, 0, 32400),
        ((420, 660), (1140, 360), (300, 300)),
        (0, 299, 300, 301, 419, 420, 421, 659, 660, 661, 1139, 1140, 1141, 1439),
    ):
        row = list(default)
        row[3] = [
            70,
            1,
            1,
            5,
            7,
            begin,
            finish,
            100,
            2,
            1,
            15,
            25,
            begin,
            finish,
            120,
            3,
            1,
            30,
            120,
            begin,
            finish,
            0,
            1,
            2,
            0,
            1,
            2,
            0,
            2,
        ]
        settings(0, records(row, 8), 1000 * (date - zone + 60 * m) - 1, zone, 2024, [1, 3, 20])
    calendar_cases = len(commands) - start_calendar
    start_prices = len(commands)
    rng = random.Random(2019121100)
    for price_mode, ratio, tax, discount in itertools.product(range(5), range(14), range(2), (0, 1)):
        for rate in (0, 7, 100, 149, 700):
            row = list(default)
            row[2] = [0, ratio, rng.randrange(12), 3]
            row[4] = [2, tax]
            row[3] = [
                rate,
                price_mode,
                discount,
                rng.choice([-2, 0, 15, 99, 800]),
                rng.choice([-1, 0, 20, 130]),
                0,
                1440,
            ] * 3 + [0] * 8
            settings(0, records(row, 28))
    price_cases = len(commands) - start_prices
    start_sizes = len(commands)
    for i, (key, _, length) in enumerate(fields):
        for n in (0, 1, length - 1, length, length + 1):
            frame = [b''] * 9
            frame[i] = fixture([(key, 10, bytes(n))])
            settings(1, frame)
        for tag, kind, payload in [('other', 10, b'abc'), (key, 6, 4), (key, 11, b'x\0')]:
            frame = [b''] * 9
            frame[i] = fixture([(tag, kind, payload)])
            settings(2, frame)
    size_cases = len(commands) - start_sizes
    start_logs = len(commands)
    play_log(b'')
    play_log(fixture([]))
    for np, nm in ((1, 2), (49, 99), (50, 100), (51, 101), (52, 102), (20, 0), (0, 100)):
        entries = [('pindex', 6, 12), ('mindex', 6, 99)]
        for i in range(max(np, nm)):
            if i < np:
                entries.append(
                    ('player', 1, [('playid', 6, i), ('iconid', 6, 15), ('name', 11, b'fixture\0')])
                )
            if i < nm:
                entries.append(('music', 1, [('playid', 6, i), ('stageno', 6, 1), ('musicid', 6, i + 42)]))
        play_log(fixture(entries))
    for item in [('name', 11, b'b' * 18), ('playid', 11, b'x\0'), ('name', 6, 9)]:
        play_log(fixture([('player', 1, [item])]))
    log_cases = len(commands) - start_logs
    masks = 0
    for region in range(4):
        for mask in range(512):
            settings(region, records(default, mask))
            masks += 1
    proc = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=90,
    )
    if proc.returncode:
        raise RuntimeError(proc.stderr[:300])
    actual = proc.stdout.splitlines()
    assert len(actual) == len(expected)
    for i, (ref, native) in enumerate(zip(expected, actual)):
        if ref != native:
            for col, (a, b) in enumerate(zip(ref.split(), native.split())):
                if a != b:
                    diffs = [j for j, (x, y) in enumerate(zip(a, b)) if x != y]
                    raise AssertionError(
                        f'case {i} field {col}, first positions {diffs[:12]}, lengths {len(a)},{len(b)}'
                    )
            raise AssertionError(f'case {i} field count')
    counts = dict(
        cases=len(commands),
        masks=masks,
        calendar=calendar_cases,
        pricing=price_cases,
        fields=size_cases,
        logs=log_cases,
        property_failures=5,
        mounted=1,
    )
    report = dict(
        status='passed',
        hashes=hashes,
        **counts,
        limits='Original game and AVS in isolated memory; file, allocation, EA3 bookkeeping and reload adapters only. One mounted settings input. All play logs synthetic. No cabinet writes, service traffic, gameplay or physical hardware.',
    )
    with args.report.open('x', encoding='utf8') as file:
        json.dump(report, file, indent=2)
        file.write('\n')
    print('PASS original cabinet comparisons', counts)


if __name__ == '__main__':
    main()

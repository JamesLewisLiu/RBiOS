"""Offline paired AVS/EA3 bookkeeping checks. Writes are byte vectors in memory only."""

import argparse
import itertools
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
from verify_ea3_bootstrap import map_pair


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / f).resolve())
        for f in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    ops = {
        exports[k]: k
        for k in (
            6,
            8,
            13,
            15,
            16,
            17,
            18,
            24,
            25,
            26,
            27,
            47,
            58,
            61,
            64,
            65,
            232,
            269,
            270,
            271,
            289,
            291,
            355,
            356,
            357,
            358,
            359,
        )
    }
    paths = [f'/dev/nvram/bookkeep{i}.xml' for i in range(3)]
    cabinet = []
    for key in paths:
        p = args.game_root / key[1:]
        if p.is_symlink() or not p.resolve().is_relative_to(args.game_root.resolve()):
            raise ValueError('Invalid cabinet input')
        cabinet.append(p.read_bytes())
    assert list(map(len, cabinet)) == [792, 792, 232]
    fd = 0x180006
    descriptor = 0x280007
    owner = ea + 0x58080
    item = position = target = now = 0
    active = False
    sequence = []
    writes = []
    waits = []
    signals = []
    job = None
    banks = []
    schedule = []
    commands = []
    expected = []
    rng = random.Random(0x199C0)
    totals = {
        'worker_cases': 0,
        'scheduled_passes': 0,
        'command_cases': 0,
        'vector_writes': 0,
        'intervals': 0,
    }

    def add(command, answer='ok'):
        commands.append(command)
        expected.append(str(answer))

    def hook(uc, address, size, unused):
        nonlocal item, position, target, active, job, now
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[address]
        value = 0

        def arg(n):
            return get(sp + n * 4)

        if op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op == 289:
            assert not active and arg(1) == 2560
            value = arena + 4096
            uc.mem_write(value, bytes(2560))
            active = True
        elif op == 291:
            assert arg(1) == arena + 4096 and active
            active = False
        elif op == 15:
            value = 0x60004
        elif op == 24:
            value = 0xC0005
        elif op == 26:
            signals.append(arg(2))
        elif op == 27:
            assert [arg(1), arg(2), arg(3)] == [0xC0005, 0xFFFFFFFF, 1]
            index = len(waits)
            assert index < len(schedule)
            waits.append(arg(5) | (arg(6) << 32))
            writes.append([])
            now, flags, timeout = schedule[index]
            put(arg(4), flags)
            value = 0x8004006E if timeout else 0
        elif op == 47:
            assert arg(1) == 0
            value = now & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, now >> 32)
        elif op == 6:
            assert [arg(1), arg(2), arg(3), arg(4)] == [ea + 0x1A6A0, owner, 4096, 3]
            job = arg(1)
            value = 0x40006
        elif op == 58:
            item = paths.index(cstr(arg(1)).decode())
            position = 0
            assert arg(2) in (1, 50)
            value = 0x80070002 if arg(2) == 1 and banks[item] is None else fd
        elif op == 61:
            assert arg(1) == fd
            chunk = banks[item][position : position + arg(3)]
            position += len(chunk)
            value = len(chunk)
            if chunk:
                uc.mem_write(arg(2), chunk)
        elif op == 64:
            assert arg(1) == fd and arg(3) == 2
            parts = []
            for i in range(2):
                ptr = get(arg(2) + 8 * i)
                n = get(arg(2) + 8 * i + 4)
                assert n <= 2560
                parts.append(bytes(u.mem_read(ptr, n)))
            assert list(map(len, parts)) == ([80, 152] if item == 2 else [148, 644])
            value = sum(map(len, parts))
            writes[-1].append((item, b''.join(parts)))
        elif op == 65:
            assert arg(1) == fd
        elif op == 269:
            assert arg(1) == 20 and arg(2) == 0
            target = arg(3)
            value = descriptor
        elif op == 270:
            assert arg(1) == descriptor
            target = 0
        elif op == 271:
            assert arg(1) == descriptor
            put(arg(2), target)
            value = 1
        elif op in (355, 359):
            raise AssertionError(('Original stopped at', hex(get(sp))))
        if op not in (17, 18, 61, 232, 271, 356, 357, 358):
            sequence.append(op)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, value)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(addr, *params):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(params) + 1), end, *params))
        u.reg_write(UC_X86_REG_ESP, sp)
        try:
            u.emu_start(addr, end, count=4000000)
        except Exception as err:
            raise RuntimeError(
                f'Unexpected original instruction at {u.reg_read(UC_X86_REG_EIP):08X}'
            ) from err
        assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    def begin(inputs, clock):
        nonlocal now, job, banks
        banks = inputs
        sequence.clear()
        writes.clear()
        waits.clear()
        signals.clear()
        now = clock
        job = None
        u.mem_write(owner, bytes(3872))
        call(ea + 0x199C0)
        assert job and not active and not target
        order = [15, 24]
        for bank in banks:
            order.extend([289, 269, 270, 291, 58])
            if bank is not None:
                order.extend([289, 65, 291])
        assert sequence == order + [6], sequence
        add('I ' + ' '.join(b.hex() if b is not None else '-' for b in banks))

    def run(timeline, real_worker=False):
        nonlocal schedule
        baseline = now
        schedule = timeline
        signals.clear()
        call(job, owner)
        assert not active and len(waits) == len(timeline) and waits[0] == 1
        sequence.clear()
        call(ea + 0x19970)
        assert signals == [0x80000003]
        assert sequence == ([47] if get(owner + 8) else []) + [26, 13, 25, 16], sequence
        totals['vector_writes'] += sum(map(len, writes))
        if real_worker:
            frames = [(i, b.hex()) for group in writes for i, b in group]
            add(
                ' '.join(
                    [
                        'W',
                        str(baseline),
                        str(now - baseline),
                        str(len(frames)),
                        *[f'{i} {b}' for i, b in frames],
                    ]
                ),
                1,
            )
            totals['worker_cases'] += 1
        else:
            add(f'B {baseline}')
            for index, (clock, mask, timeout) in enumerate(timeline[:-1]):
                current = dict(writes[index])
                signals_seen = sum(1 << bank for bank in current)
                assert list(current) == sorted(current)
                add(f'T {clock} {mask} {int(timeout)}', f'{signals_seen} {waits[index+1]}')
                add('V ' + ' '.join(current[i].hex() if i in current else '-' for i in range(3)), 1)
                totals['scheduled_passes'] += 1
        return writes

    def command(code, a=0, b=0):
        # Only generated operations on synthetic banks are exercised here.
        signals.clear()
        output = arena + 24000
        args = [a & 0xFFFFFFFF, b & 0xFFFFFFFF]
        if code == 6:
            args.append(output)
        if code == 8:
            args.extend([output, output + 4])
        value = call(ea + 0x198F0, code, *args)
        assert len(signals) <= 1
        result = [value, signals[0] if signals else 0]
        for i in range((8, 53, 7, 24)[b] if code == 6 else 2 if code == 8 else 0):
            result.append(get(output + i * 4))
        add(f'C {now} {code} {args[0]} {args[1]}', ' '.join(map(str, result)))
        totals['command_cases'] += 1

    # The actual input bytes stay in the local pipe; the native test reports
    # only a byte-equality bit. No source record, setting or counter is logged.
    epoch = 1700000000000
    for mask in range(8):
        begin([None if mask & (1 << i) else b for i, b in enumerate(cabinet)], epoch)
        run([(epoch, 0, True), (epoch + 2500, 0x80000003, False)], True)
    for i in range(16):
        begin([None] * 3, epoch)
        command(0, 1)
        command(2, 1, 0)
        command(3)
        command(1, rng.randint(-57600, 57600))
        command(5)
        for j in range(15):
            now += rng.randrange(3600000 * 13 * 24)
            command(7, j % 2, rng.randrange(0, 1000))
            command(10, rng.randrange(0, 3601))
            command(12, rng.randrange(32), rng.getrandbits(32))
        for channel, period in itertools.product(range(2), range(4)):
            command(6, channel, period)
            command(8, channel, period)
        for kind in range(5):
            command(9, kind, rng.getrandbits(32))
        command(11, rng.getrandbits(32))
        command(2, 0, 1)
        command(3)
        if i % 3 == 0:
            command(4)
            command(3)
        if i % 2:
            command(2, 1, 0)
        timeline = [
            (now, 7, False),
            (now + 999, 0, True),
            (now + 1000, 0, True),
            (now + 2000, 7, False),
            (now + 2300, 0x80000003, False),
        ]
        frames = dict(run(timeline)[0])
        totals['intervals'] += 1
        begin([frames[j] for j in range(3)], epoch)
        run([(epoch, 0, True), (epoch + 2500, 0x80000003, False)], True)
    for start in (0, 1, 3599999, 3600000, 3600001, 0xFFFFFFF0, 0x100000010, epoch):
        begin([None] * 3, start)
        offsets = [0, 1, 999, 1000, 1001, 11000, 123456, 3599999, 3600000, 3900000]
        run([(start + n, 0, True) for n in offsets] + [(start + 3900001, 0x80000003, False)])
        totals['intervals'] += 1
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=120,
    )
    if result.returncode:
        raise AssertionError(('Native bookkeeping process failed', result.returncode))
    actual = result.stdout.splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (a, b) in enumerate(zip(actual, expected)):
        if a != b:
            raise AssertionError(('Comparison failed', i, commands[i].split()[0], len(a), len(b)))
    with args.report.open('x', encoding='utf8') as fp:
        json.dump(
            dict(
                status='passed',
                source_sha256=hashes,
                **totals,
                limits='Paired original property, bookkeeping startup, command, worker and shutdown instructions. File vectors are in memory. Clock, wait, allocation, descriptor, lock and task scheduling are fixtures. No original file writes, server or player data.',
            ),
            fp,
            indent=2,
        )
    print('PASS original EA3 bookkeeping comparisons', totals)


if __name__ == '__main__':
    main()

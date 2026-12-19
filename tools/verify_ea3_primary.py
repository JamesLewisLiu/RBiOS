"""Offline comparison of EA3 primary storage, packed control machines and module selection."""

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
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_EDX,
        UC_X86_REG_EIP,
        UC_X86_REG_ESP,
        UC_X86_REG_EBP,
    )

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    ops = {
        exports[k]: k
        for k in (6, 8, 13, 15, 16, 17, 18, 24, 25, 26, 27, 47, 232, 288, 291, 355, 356, 357, 358)
    }
    base = 0x9000000
    u.mem_map(base, 0x100000)
    next_block = base
    commands, expected = [], []
    owned, sequence = {}, []
    signals, locks, events, launched, waits = [], [], [], [], []
    action_calls = []
    commit = []
    notices = []
    machine = arena + 12288

    def reset():
        nonlocal next_block
        assert not owned and not locks and not events
        next_block = base
        for trace in (signals, sequence, launched, waits):
            trace.clear()

    def hook(uc, address, size, unused):
        nonlocal next_block
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[address]
        value = 0

        def arg(n):
            return get(sp + n * 4)

        if op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
        elif op == 288:
            assert arg(2) == 0
            size = arg(1)
            assert 0 < size < 0x80000
            value = next_block
            next_block += (size + 63) & ~63
            assert next_block < base + 0x100000
            uc.mem_write(value, bytes(size))
            owned[value] = size
            sequence.append('+' + str(size))
        elif op == 291:
            if arg(1):
                sequence.append('-' + str(owned.pop(arg(1))))
        elif op == 15:
            value = 0x60004 + len(locks)
            locks.append(value)
        elif op == 24:
            value = 0xC0004 + len(events)
            events.append(value)
        elif op == 16:
            locks.remove(arg(1))
        elif op == 25:
            events.remove(arg(1))
        elif op in (17, 18):
            assert arg(1) in locks
        elif op == 26:
            signals.append([arg(1), arg(2)])
        elif op == 27:
            assert [arg(i) for i in (2, 3, 5, 6)] == [0xFFFFFFFF, 1, 0, 0]
            assert arg(1) == get(launched[0] + 44)
            waits.append(arg(1))
            put(arg(4), 2)
        elif op == 47:
            value = 1000
            uc.reg_write(UC_X86_REG_EDX, 0)
        elif op == 6:
            assert arg(1) == ea + 0xE640 and [arg(3), arg(4)] == [32768, 2]
            launched.append(arg(2))
            value = 0x4000A
        elif op in (8, 13):
            assert arg(1) == 0x4000A
        elif op == 355:
            raise AssertionError('Fatal branch in original')
        elif op == 'action':
            assert arg(1) == machine
            entry = get(machine + 20) + uc.reg_read(UC_X86_REG_EBP)
            assert get(entry + 8) == address
            value = results[min(1, len(action_calls))]
            action_calls.append(chr(get(entry) & 255))
            put(machine + 44, 42 + len(action_calls))
        elif op == 'commit':
            commit.append(get(get(machine + 20) + uc.reg_read(UC_X86_REG_EBP)) & 255)
            return
        elif op == 'notice':
            assert arg(1) == machine
            notices.append(struct.unpack('<i', uc.mem_read(sp + 8, 4))[0])
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, value & 0xFFFFFFFF)

    def call(addr, *params, eax=0, edx=0, stop=end):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(params) + 1), end, *[x & 0xFFFFFFFF for x in params]))
        for reg, val in [(UC_X86_REG_EAX, eax), (UC_X86_REG_EDX, edx), (UC_X86_REG_ESP, sp)]:
            u.reg_write(reg, val)
        try:
            u.emu_start(addr, stop, count=500000)
        except Exception as err:
            raise RuntimeError(
                f'Unexpected call at {u.reg_read(UC_X86_REG_EIP):08X} from {addr:08X}'
            ) from err
        assert u.reg_read(UC_X86_REG_EIP) == stop
        return u.reg_read(UC_X86_REG_EAX)

    # Each table has three rows, a distinct event width and 12-byte actions.
    tables = [
        (0x5334C, 5, 0x532C0, 9),
        (0x54180, 6, 0x4D5E0, 13),
        (0x53740, 6, 0x4BD60, 9),
        (0x54240, 4, 0x541E0, 8),
        (0x539A0, 4, 0x53940, 8),
        (0x542D4, 3, 0x54280, 7),
    ]
    for _, _, at, n in tables:
        for i in range(n):
            fn = get(ea + at + i * 12 + 8)
            if fn:
                ops[fn] = 'action'
    ops[end + 64] = 'notice'
    ops[ea + 0x25FA0] = 'commit'
    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)
    # Include the previously captured set, the selected cabinet buffer size,
    # and additional alias, timeout, event-capacity and alignment boundaries.
    cases = [
        (*case, 256)
        for case in itertools.product(
            (0, 1), ('ascii', 'shift-jis', 'none', 'utf-8'), (0, 4096, 8192), (0, 12345)
        )
    ]
    cases.extend(
        itertools.product(
            (0, 1),
            ('SHIFT_JIS', 'sjis', 'UTF8', 'iso_8859-1', 'EUC_JP', 'other'),
            (1, 102400),
            (60000, 0xFFFFFFFF),
            (1, 17),
        )
    )
    for pcbevent, encoding, bufsize, timeout, queue in cases:
        reset()
        for i, text in enumerate(
            (
                '0A',
                'fixture',
                'soft',
                'fixture',
                'MBR:J:A:A:2019121100',
                'MBR',
                'J',
                'A',
                'A',
                '2019121100',
                encoding,
            )
        ):
            pos = arena + 2048 + i * 128
            put(arena + 4 * i, pos)
            u.mem_write(pos, text.encode() + b'\0')
        for i, val in enumerate(
            (1, 15, 60, 15, 900, queue, 128, 160, 3600, 86400, 21600, 0, bufsize, timeout)
        ):
            put(arena + 44 + 4 * i, val)
        put(ea + 0x56190 + 4 * 4, pcbevent)
        obj = call(ea + 0xBE98, edx=arena)
        assert obj == base and get(obj + 4) == obj
        assert u.mem_read(obj + 8, 100) == u.mem_read(arena, 100)
        x = get(obj + 116)
        assert launched == [x]
        assert get(x) == x + 88 and get(x + 12) == x + 88 + get(x + 4) and get(x + 4) == get(x + 16)
        machines = []
        for off in range(132, 156, 4):
            owner = get(obj + off)
            if not owner:
                machines.append('-')
                continue
            assert get(owner + 16) == 3 and get(owner + 28) == obj
            assert get(owner + (288 if off == 140 else 176)) == 1000
            if off == 140:
                assert get(owner + 304) == 32 and get(owner + 316) == queue
            machines.append(
                ':'.join(
                    map(
                        str,
                        [
                            owned[owner],
                            get(owner),
                            get(owner + 12),
                            get(owner + 24),
                            bytes(u.mem_read(owner + 48, 128)).hex(),
                        ],
                    )
                )
            )
        used = sum((size + 63) & ~63 for size in owned.values())
        row = [
            get(obj + 112),
            get(x + 4),
            get(x + 28),
            get(x + 52),
            sum(s != '-' for s in machines),
            used,
            len(events),
            len(locks),
            *machines,
        ]
        # Execute the worker's stop-with-empty-queue path separately from
        # disposal. No requests or Windows threads are created by the oracle.
        u.mem_write(x + 60, b'\x01')
        call(ea + 0xE640, x)
        assert waits == [get(x + 44)] and signals == [[get(x + 44), 2]]
        call(ea + 0xC364, eax=obj)
        assert len(signals) == 2 and signals[0] == signals[-1]
        assert not owned and not locks and not events
        commands.append(f'O {pcbevent} {encoding} {bufsize} {timeout} {queue}')
        expected.append(' '.join(map(str, row)) + ' ' + ','.join(sequence) + ',')
    counts = {'owners': len(commands)}
    rng = random.Random(0xBE98)
    for i in range(1024):
        initial = rng.getrandbits(32)
        values = [rng.choice((-1, 0, 1, rng.randint(-128, 65535))) for _ in range(3)] + [
            rng.getrandbits(8),
            rng.getrandbits(8),
        ]
        put(machine, initial)
        call(ea + 0x26000, machine, *values)
        commands.append('P ' + ' '.join(map(str, [initial, *values])))
        expected.append(str(get(machine)))
    counts['state_words'] = len(commands) - sum(counts.values())
    # No real XRPC, card or cabinet action is invoked. Bound callbacks only
    # supply signed outcomes; original code selects, commits and notifies.
    for kind, (cells, width, actions, n) in enumerate(tables):
        u.mem_write(machine, bytes(352))
        assert call(ea + 0x26080, machine, ea + cells, width, 3, ea + actions, n, end + 64, arena) == 0
        for row, col in itertools.product(range(3), range(width)):
            for results in itertools.product((-2147483648, -1, 0, 1, 2147483647), repeat=2):
                initial = (rng.getrandbits(32) & ~63) | row
                put(machine, initial)
                put(machine + 4, 0)
                put(machine + 44, 0)
                action_calls.clear()
                commit.clear()
                notices.clear()
                call(ea + 0x25F00, machine, col)
                assert len(notices) <= 1 and len(commit) <= 1
                commands.append(f'M {kind} {initial} {col} {results[0]} {results[1]}')
                expected.append(
                    ' '.join(
                        map(
                            str,
                            [
                                get(machine),
                                get(machine + 4),
                                commit[0] if commit else 0,
                                notices[0] if notices else -99,
                                get(machine + 44),
                                ''.join(action_calls) or '-',
                            ],
                        )
                    )
                )
    counts['transitions'] = len(commands) - sum(counts.values())
    for mask in range(16):
        reset()
        locks.append(0x60004)
        put(ea + 0x562C0, locks[0])
        put(ea + 0x562C4, 0)
        for i, items in enumerate(((b'package', b'userid.ctou'), (b'cardmng.inquire',), (b'userdata',))):
            vec = arena + 24576 + i * 256
            put(ea + 0x5625C + 8 * i, vec)
            # The initial XRPC owner retains pointers to these three records.
            put(ea + 0x5630C + 4 * i, ea + 0x5625C + 8 * i)
            for j, key in enumerate(items):
                put(vec + 4 * j, vec + 32 + 64 * j)
                u.mem_write(vec + 32 + 64 * j, key + b'\0')
            put(vec + 4 * len(items), 0)
        u.mem_write(ea + 0x56158, bytes([7 if mask & (1 << i) else 0 for i in range(4)]))
        call(ea + 0xAFFF, stop=ea + 0xB05F)
        module = get(ea + 0x562C4)
        row = [len(owned), sum((size + 63) & ~63 for size in owned.values())]
        while module:
            row.append(cstr(get(module)).decode() + ':' + ''.join(str(x) for x in u.mem_read(module + 20, 2)))
            method = get(module + 16)
            j = 0
            while get(method):
                info = str(get(method + 16)) + ''.join(str(x) for x in u.mem_read(method + 20, 4))
                flags = ''.join(str(x) for x in u.mem_read(module + 28 + j * 3, 3))
                row.append(cstr(get(method)).decode() + ':' + info + ':' + flags)
                method += 28
                j += 1
            module = get(module + 12)
        commands.append(f'R {mask}')
        expected.append(' '.join(map(str, row)))
        call(ea + 0x10F60)
        assert not owned and not locks
    counts['optional_registrations'] = len(commands) - sum(counts.values())
    actual = subprocess.check_output(
        [str(args.executable), '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=120
    ).splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (native, source) in enumerate(zip(actual, expected)):
        if native != source:
            diff = next(
                (n for n, (a, b) in enumerate(zip(native, source)) if a != b), min(len(native), len(source))
            )
            raise AssertionError((i, commands[i], diff, native[diff : diff + 100], source[diff : diff + 100]))
    with args.report.open('x', encoding='utf8') as fp:
        json.dump(
            dict(
                status='passed',
                source_sha256=hashes,
                **counts,
                limits='Paired original allocation, worker stop, shutdown, state-machine and optional registration instructions. Scripted action outcomes, host resource, clock, task and log fixtures. Native C++ uses real AVS resources. No method invocation, active client loop or network.',
            ),
            fp,
            indent=2,
        )
    print('PASS original EA3 primary comparisons', counts)


if __name__ == '__main__':
    main()

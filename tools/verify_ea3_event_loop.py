"""Compare original EA3 event routing, offline XRPC rejection, timers and share notifications."""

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
    )

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    ops = {
        exports[k]: k
        for k in (6, 8, 13, 15, 16, 17, 18, 24, 25, 26, 27, 47, 232, 257, 288, 289, 291, 355, 356, 357, 358)
    }
    base = 0x9000000
    u.mem_map(base, 0x100000)
    next_block = base
    commands, expected = [], []
    owned, sequence = {}, []
    signals, locks, events, launched, waits = [], [], [], [], []
    pending = 0
    path = []
    admission = []
    overrideFailures = []
    discarded = []
    product = 0

    def hook(uc, address, size, unused):
        nonlocal next_block, pending
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[address]
        value = 0

        def arg(n):
            return get(sp + n * 4)

        if op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
        elif op in (288, 289):
            if op == 288:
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
            assert arg(1) in locks or arg(1) in (0x60070, 0x60071)
        elif op == 26:
            signals.append(arg(2))
            pending |= arg(2)
        elif op == 27:
            assert arg(1) == get(obj + 108) and arg(3) == 1
            bits = pending & arg(2)
            pending &= ~bits
            if not bits:
                bits = 0x80000000
            waits.append(bits)
            put(arg(4), bits)
            assert len(waits) < 12
        elif op == 'visit':
            path.append(address - ea)
            return
        elif op == 'input':
            assert cstr(arg(1)) == b'services'
            return
        elif op == 'unexpected':
            raise RuntimeError('not an idle transaction')
        elif op == 47:
            value = 1000
            uc.reg_write(UC_X86_REG_EDX, 0)
        elif op == 6:
            assert (arg(1) - ea, arg(3), arg(4)) in [(0xE640, 32768, 2), (0xC770, 8192, 2)]
            launched.append(arg(2))
            value = 0x40009 + len(launched)
        elif op in (8, 13):
            assert arg(1) in (0x4000A, 0x4000B)
        elif op == 355:
            raise AssertionError('Fatal branch in original')
        elif op == 'return':
            admission.append(struct.unpack('<i', struct.pack('<I', uc.reg_read(UC_X86_REG_EAX)))[0])
            return
        elif op == 'product':
            value = product
        elif op == 'class':
            value = -1
        elif op == 'discard':
            discarded.append(1)
        elif op == 356 and cstr(arg(2)) == b'override config failed.':
            overrideFailures.append(1)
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

    # The original tick loop uses real state machines and the original
    # callback tables. Only the waits and platform resources are fixtures.
    ops.update(
        {ea + 0xDA72: 'return', ea + 0xC330: 'product', ea + 0x112F0: 'class', ea + 0x2F0B0: 'discard'}
    )
    for off in (
        0x25790,
        0x257B4,
        0x168C0,
        0x168E0,
        0x25F00,
        0x16200,
        0xDA40,
        0xD29C,
        0xD840,
        0x2BAC0,
        0x25D10,
    ):
        ops[ea + off] = 'visit'
    ops[ea + 0x11AF0] = 'input'
    ops[ea + 0xD910] = 'unexpected'
    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)
    for pcb, on, registered in itertools.product((0, 1), repeat=3):
        for group in (path, signals, waits, events, locks, launched, sequence, owned):
            group.clear()
        next_block = base
        pending = 0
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
                'ascii',
            )
        ):
            ptr = arena + 2048 + 128 * i
            put(arena + 4 * i, ptr)
            u.mem_write(ptr, text.encode() + b'\0')
        for i, n in enumerate((1, 15, 60, 15, 900, 256, 128, 160, 3600, 86400, 21600, 0, 102400, 60000)):
            put(arena + 44 + i * 4, n)
        put(ea + 0x56190, on)
        put(ea + 0x561A0, pcb)
        put(ea + 0x562C0, 0x60070)
        put(ea + 0x59494, 0x60071)
        put(ea + 0x5948C, 0)
        put(ea + 0x562C4, 0)
        for i in range(3):
            put(ea + 0x5630C + 4 * i, ea + 0x5625C + 8 * i)
            put(ea + 0x5625C + 8 * i, 0)
        for i in range(7):
            lo, hi, fn = struct.unpack('<III', u.mem_read(ea + 0x469A0 + 12 * i, 12))
            for j in range(lo, hi):
                put(ea + 0x561B4 + 4 * j, fn)
        admission.clear()
        if registered:
            call(ea + 0x29820)
        obj = call(ea + 0xBE98, edx=arena)
        put(ea + 0x56180, obj)
        assert call(ea + 0xC0E4, eax=obj) == 0
        call(ea + 0xC770, obj)
        service = get(obj + 132)
        assert waits[:-1] == signals and len(waits) == 4 and waits[-1] == 0x80000000
        assert path[:8] == [0x25790, 0x257B4, 0x168C0, 0x168E0, 0x25F00, 0x16200, 0xDA40, 0xD29C]
        assert sequence[-2:] == ['+440', '-440'] and len(admission) == 1
        commands.append(f'A {pcb} {on} {registered}')
        expected.append(
            ' '.join(
                map(
                    str,
                    [
                        admission[0],
                        get(ea + 0x5948C),
                        get(service),
                        get(service + 4),
                        get(service + 36),
                        get(service + 40),
                        *signals,
                    ],
                )
            )
        )
    counts = {'event_sequences': len(commands)}
    # Exercise the primary-only branch with synthetic machine notice words.
    # The zero client count in the supplied configuration adds no other owners.
    obj = arena + 1024
    u.mem_write(obj, bytes(156))
    put(obj + 4, obj)
    put(obj + 108, 0xC002F)
    put(ea + 0x59490, 1)
    put(ea + 0x59488, 0)
    for event, aps, order in itertools.product((0, 1), (0, 1), itertools.product((0, 1, 2, 3), repeat=6)):
        signals.clear()
        pending = 0
        put(ea + 0x561A8, event)
        put(ea + 0x561B0, aps)
        put(ea + 0x5948C, 2)
        values = [2, event, aps]
        ptrs = []
        for i, n in enumerate(order):
            target = arena + 10000 + i * 512
            ptrs.append(target)
            put(target + 36, n)
            put(obj + 132 + 4 * i, target)
            values.extend([1, n])
        call(ea + 0x25790, obj, 28)
        assert len(signals) <= 1
        commands.append('G ' + ' '.join(map(str, values)))
        expected.append(' '.join(map(str, [get(ea + 0x5948C), pending, *[get(ptr + 36) for ptr in ptrs]])))
    counts['group_cases'] = len(commands) - counts['event_sequences']
    # Compare equal-time insertion, cancellation and head removal. Split
    # ready/deferred bits as at 1000C770, independently of a host clock.
    rng = random.Random(20191211)
    for _ in range(80):
        head = arena + 2048
        timers = [arena + 4096 + 32 * i for i in range(6)]
        u.mem_write(head, bytes(4))
        u.mem_write(timers[0], bytes(192))
        parts = ['T', '32']
        row = ''
        for i in range(32):
            action = rng.randrange(16)
            deadline = rng.choice([0, 100, 100, 200, 0x100000002, 0xFFFFFFFFFFFFFFFE])
            mask = rng.randint(1, 0x7FFFFFFF)
            parts.extend(map(str, [action, deadline, mask]))
            if action < 6:
                timer = timers[action]
                call(ea + 0x29760, head, timer)
                u.mem_write(timer, struct.pack('<Q', deadline))
                put(timer + 16, mask)
                call(ea + 0x297A0, head, timer)
            elif action < 12:
                call(ea + 0x29760, head, timers[action - 6])
            elif get(head):
                timer = get(head)
                bits = get(timer + 16)
                row += f'{bits&mask}:{bits&~mask}/'
                call(ea + 0x29760, head, timer)
                put(timer + 16, 0)
            row += f'{timers.index(get(head)) if get(head) else -1},'
        commands.append(' '.join(parts))
        expected.append(row)
    counts['timer_sequences'] = 80
    cases = [
        '/?period=120&min_force=60',
        '/?period=1&period=4',
        '/?period=1&min_force=x&period=3',
        '/?bad=3&period=5',
        '/?period',
        '/?auto_download',
        '/?period=1&&min_force=2',
        '/?period=1&',
        '/?max_size=4294967298',
        '/?discard_cache=7&discard_cache=7&discard_cache=2',
        '/?period=1;min_force=2',
        '/?period= 10',
    ]
    for key, value in itertools.product(
        (
            'period',
            'min_force',
            'auto_download',
            'nouse_rest_cache',
            'max_size',
            'retry_time_server',
            'retry_time_direct',
            'max_bps_server',
            'max_bps_direct',
        ),
        ('0', '1', '+3', '0123', '0x1F', '-4', '08', '25000001', '4294967298', 'bad'),
    ):
        cases.append('/?' + key + '=' + value)
    for product, query in itertools.product((0, 1), cases):
        overrideFailures.clear()
        discarded.clear()
        next_block = base + 0x80000
        u.mem_write(ea + 0x59680, bytes(216))
        u.mem_write(ea + 0x5974B, b'\1')
        put(ea + 0x59560, 0)
        u.mem_write(arena + 22, query.encode() + b'\0')
        assert call(ea + 0x29480, arena) == 1
        commands.append(f'P {product} {query.encode().hex()}')
        expected.append(
            f'{int(not overrideFailures)} {get(ea+0x59560)} {len(discarded)} {u.mem_read(ea+0x59680,216).hex()}'
        )
    counts['override_cases'] = 2 * len(cases)
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=120,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:150])
    actual = result.stdout.splitlines()
    assert len(actual) == len(expected) == len(commands)
    for i, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            at = next((j for j, (a, b) in enumerate(zip(left, right)) if a != b), min(len(left), len(right)))
            raise AssertionError(
                f'Event comparison {i} {commands[i][:76]} at {at}: {left[at:at+33]} vs {right[at:at+33]}'
            )
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Original isolated primary task and offline services.get admission, group gates, timer list and share callbacks. Clock, waits, task/lock admission, allocations and unavailable service data are fixtures. No remote service, positive transport or game main execution.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS EA3 active event comparisons', counts)


if __name__ == '__main__':
    main()

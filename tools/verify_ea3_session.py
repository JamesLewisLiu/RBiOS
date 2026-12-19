"""Compare offline EA3 keepalive, session setup and client inputs with the paired original DLLs."""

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
        raise RuntimeError('Assertions required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / f).resolve())
        for f in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the cabinet')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_ECX,
        UC_X86_REG_EDX,
        UC_X86_REG_EIP,
        UC_X86_REG_ESP,
        UC_X86_REG_EBP,
        UC_X86_REG_EBX,
    )

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    nodes, descriptors = {}, {}
    trace, reads, signals = [], [], []
    ticks = 0
    fatal = False
    event_count = wait_count = 0

    def reset():
        nonlocal ticks, fatal, event_count, wait_count
        ticks = 1000
        fatal = False
        event_count = wait_count = 0
        trace.clear()
        reads.clear()
        signals.clear()
        descriptors.clear()
        nodes.clear()

    ordinals = {
        exports[k]: k
        for k in (
            3,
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
            104,
            128,
            144,
            158,
            164,
            207,
            232,
            269,
            270,
            288,
            289,
            291,
            355,
            356,
            357,
            358,
        )
    }
    steps = (
        0x13680,
        0x13AD0,
        0x13560,
        0x1CD90,
        0x1BC70,
        0x1CC80,
        0x161E0,
        0x16BF0,
        0x26A80,
        0x0BCBC,
        0x0BD40,
        0x0BE98,
        0x26870,
        0x16640,
    )

    def hook(uc, address, size, unused):
        nonlocal ticks, fatal, event_count, wait_count
        if address - ea in steps:
            trace.append(address - ea)
            if address == ea + 0xBE98:
                uc.emu_stop()
            return
        op = ordinals[address]
        sp = uc.reg_read(UC_X86_REG_ESP)

        def arg(n):
            return get(sp + 4 * n)

        value = 0
        if op == 3:
            value = 0x12345
        elif op == 6:
            assert [arg(i) for i in (1, 2, 3, 4)] == [ea + 0x1BC70, 0, 4096, 2]
            value = 0x40005
        elif op == 15:
            value = 0x60004
        elif op == 24:
            event_count += 1
            value = 0xC0005 + event_count
        elif op == 26:
            signals.append(arg(2))
        elif op == 27:
            assert [arg(i) for i in range(1, 7)] == [0xC0006, 0xFFFFFFFF, 1, 0, 1000, 0]
            wait_count += 1
            if wait_count == 2:
                uc.mem_write(ea + 0x58FD0, b'\1')
            value = 0x8004006E
        elif op == 47:
            assert arg(1) == 0
            value = ticks
            ticks += 1
            uc.reg_write(UC_X86_REG_EDX, 0)
        elif op == 104:
            assert arg(1) == 2
            value = 0x80070006  # no raw socket available
        elif op == 144:
            assert not arg(1) and arg(2) == 0x1234
            value = nodes.get(cstr(arg(3)).decode(), 0)
        elif op == 158:
            assert arg(1) == 0x2468 and not arg(2) and arg(6) == 4
            key = cstr(arg(3)).decode()
            variant = len(reads)
            name = ('server', 'center', 'router')[variant // 3]
            assert key == 'keepalive/' + name + '/' + ('addr', 'short_interval', 'long_interval')[variant % 3]
            assert arg(4) == (12, 7, 7)[variant % 3]
            reads.append(key)
            if miss == variant:
                value = 0x80070002
            else:
                i = variant // 3
                put(arg(5), ((10 + i) << 24 | 0x200C0, 1300 + i, 5100 + i)[variant % 3])
                value = 4
        elif op == 164:
            assert cstr(arg(1)) == b'/dev/nvram/keepalive.xml' and [arg(i) for i in (2, 3, 4)] == [
                1,
                arena + 4096,
                1456,
            ]
            value = 0x2468 if miss != 9 else 0
        elif op == 207:
            assert cstr(arg(1)) == b'/env/avs2/revision'
            uc.mem_write(arg(2), b'r6631\0')
            value = 6
        elif op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
        elif op == 269:
            assert arg(1) == 16 and arg(2) == ea + 0x133A0
            if len(descriptors) < capacity:
                value = 0x200010 + len(descriptors)
                descriptors[value] = (arg(2), arg(3))
        elif op == 270:
            # Dispatch the original close callback using a synthetic descriptor map.
            callback, record = descriptors.pop(arg(1))
            put(sp + 4, record)
            uc.reg_write(UC_X86_REG_EIP, callback)
            return
        elif op == 288:
            assert arg(1) == 1456 and arg(2) == 0
            value = arena + 4096
            uc.mem_write(value, bytes(1456))
        elif op == 289:
            assert arg(1) < 1024
            value = arena + 8192
            uc.mem_write(value, bytes(arg(1)))
        elif op == 291:
            assert arg(1) in (arena + 4096, arena + 8192)
        elif op == 355:
            fatal = True
            uc.emu_stop()
            return
        if op not in (17, 18, 232, 356, 357, 358):
            trace.append(op)
        uc.reg_write(UC_X86_REG_EAX, value)
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EIP, get(sp))

    for at in (*ordinals, *(ea + i for i in steps)):
        u.hook_add(UC_HOOK_CODE, hook, begin=at, end=at)

    def call(address, *args, stop=end):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(args) + 1), end, *args))
        u.reg_write(UC_X86_REG_ESP, sp)
        try:
            u.emu_start(address, end, count=300000)
        except Exception as e:
            raise RuntimeError(
                f'Error at {u.reg_read(UC_X86_REG_EIP):08X} in {address:08X}, trace={trace[-15:]}'
            ) from e
        if not fatal:
            assert u.reg_read(UC_X86_REG_EIP) == stop
        return u.reg_read(UC_X86_REG_EAX)

    def node(name, raw):
        at = arena + 16384 + 64 * len(nodes)
        nodes[name] = at
        v = raw + b'\0'
        u.mem_write(at, bytes(48))
        put(at + 44, 11 << 24 | len(v))
        if len(v) <= 4:
            u.mem_write(at + 28, v)
        else:
            where = arena + 20000 + 128 * len(nodes)
            u.mem_write(where, v)
            put(at + 28, at - where)

    commands, expected = [], []
    for product, miss, capacity in itertools.product((0, 1), range(-1, 10), range(4)):
        reset()
        u.mem_write(ea + 0x56258, bytes([product]))
        call(ea + 0x13680)
        commands.append(f'K {product} {miss} {capacity}')
        assert trace[:5] == [0x13680, 288, 15, 24, 104]
        assert fatal == bool(product)
        if fatal:
            expected.append('ERROR')
            continue
        assert not get(ea + 0x56B44) and not get(ea + 0x56B48) and (get(ea + 0x56B50) & 65535) == 0x2345
        assert 6 not in trace and len(descriptors) == capacity
        assert len(reads) == (0 if capacity < 3 or miss == 9 else (9 if miss < 0 else miss + 1))
        row = [get(ea + 0x57800), int(len(reads) == 9 and miss < 0), len(descriptors), 1472]
        record = get(ea + 0x577FC)
        while record:
            assert descriptors[get(record + 8)][1] == record
            row.extend(
                [
                    get(record + 12),
                    cstr(record + 16).decode(),
                    get(record + 32),
                    get(record + 36),
                    get(record + 40),
                    get(record + 88),
                ]
            )
            record = get(record + 4)
        call(ea + 0x13560)
        assert not descriptors and not get(ea + 0x577FC) and signals == [0x80000000] * (capacity + 1)
        assert trace[-3:] == [25, 16, 291]
        expected.append(' '.join(map(str, row)))
    counts = {'keepalive_cases': len(commands)}
    for group in [b'', b'a_b:9', b'0' * 15, b'0' * 16, b'0' * 17] + [
        b'a' + bytes([c]) for c in range(1, 256)
    ]:
        reset()
        node('soft/model', b'MBR')
        node('sidmgr/cardgid', group)
        call(ea + 0x1CD90, 0x1234)
        commands.append('S ' + (group.hex() or '-'))
        expected.append('ERROR' if fatal else cstr(ea + 0x58FB0).hex())
        if not fatal:
            assert trace[-4:] == [15, 24, 24, 6]
            call(ea + 0x1CC80, 0)
            assert trace[-6:] == [26, 13, 8, 25, 16, 25]
    counts['session_group_cases'] = len(commands) - sum(counts.values())
    rng = random.Random(0xBE98)
    for flags in range(32):
        reset()
        seed = rng.randrange(0xFFFFFFFF)
        for key, v in [
            ('soft/model', b'MBR'),
            ('soft/dest', b'J'),
            ('soft/spec', b'A'),
            ('soft/rev', b'A'),
            ('soft/ext', b'2019121100'),
            ('id/pcbid', b'0A'),
            ('id/hardid', b'fixture'),
            ('id/softid', b'soft'),
            ('id/accountid', b'fixture'),
            ('sidmgr/cardgid', b'group:1' if flags & 1 else b''),
        ]:
            node(key, v)
        conf = ea + 0x55F80
        u.mem_write(conf, bytes(496))
        assert call(avs + 0x6C80, 0, 0x1234, conf, ea + 0x52CA0) & 255
        for i in range(5):
            u.mem_write(conf + 424 + i, bytes([7 + i if flags & (1 << i) else 0]))
        for i in range(12):
            put(conf + (332 + 4 * i if i < 2 else 432 + 4 * (i - 2)), seed + i * 31)
        u.mem_write(ea + 0x56190, bytes(u.mem_read(ea + 0x46A00, 32)) + bytes(4))
        finalizers = call(avs + 0x24790, arena + 32000, 272, 32)
        put(ea + 0x56234, finalizers)
        u.reg_write(UC_X86_REG_EBP, 0x1234)
        u.reg_write(UC_X86_REG_EBX, 1)
        call(ea + 0xAE82, stop=ea + 0xBE98)
        assert not fatal and trace[-1] == 0xBE98
        assert [get(finalizers + 12 + i * 8) for i in range(4)] == [
            ea + 0x1CC80,
            ea + 0x16640,
            ea + 0x16640,
            ea + 0x26870,
        ]
        arguments = u.reg_read(UC_X86_REG_EDX)
        info = get(ea + 0x57848)
        assert get(info + 8) == 2 and get(ea + 0x594B0) > 0
        row = [
            cstr(ea + 0x58FB0).hex(),
            *[get(ea + 0x56190 + 4 * i) for i in range(9)],
            get(ea + 0x5782C) & 65535,
            cstr(get(info + 16)).hex(),
            cstr(get(info + 20)).hex(),
            cstr(ea + 0x594A0).hex(),
        ]
        row.extend(cstr(get(arguments + 4 * i)).hex() or '-' for i in range(11))
        row.extend(get(arguments + 4 * i) for i in range(11, 25))
        expected.append(' '.join(map(str, row)))
        commands.append(f'P {flags} {seed}')
        call(ea + 0x1BC70)
        assert wait_count == 2
        trace.clear()
        call(avs + 0x24610, finalizers)
        assert [a for a in trace if a in steps] == [0x26870, 0x16640, 0x16640, 0x1CC80]
        assert not get(ea + 0x58FC0) and not get(ea + 0x58FC4) and not get(ea + 0x58FD4)
    counts['client_input_cases'] = len(commands) - sum(counts.values())
    native = subprocess.check_output(
        [str(args.executable), '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=90
    ).splitlines()
    assert len(native) == len(expected), (len(native), len(expected))
    for i, (actual, original) in enumerate(zip(native, expected)):
        if actual != original:
            raise AssertionError((i, commands[i], actual[:320], original[:320]))
    with args.report.open('x', encoding='utf8') as out:
        json.dump(
            dict(
                status='passed',
                source_sha256=hashes,
                **counts,
                limits='No transport, real cabinet IDs or authenticated sessions. Original raw socket failure, property search/backup, descriptors, synchronization, environment, clock and allocation use synthetic fixtures. Idle worker waits are scripted. The controller stops at ea3_new entry.',
            ),
            out,
            indent=2,
        )
    print('PASS EA3 offline session comparisons', counts)


if __name__ == '__main__':
    main()

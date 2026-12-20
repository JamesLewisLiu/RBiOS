"""Compare original cache listener and offline discovery instructions without opening a peer connection."""

import argparse
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair


def listener(root, commands, expected):
    # No OS handles. Exercise the original bind and shutdown branches with
    # synthetic results, including both sides of the last retry boundary.
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP, UC_X86_REG_EAX

    u, a, e, h, ex, arena, stack, end, put, get, cstr = map_pair(root)
    record = e + 0x599A8
    ops = {ex[n]: n for n in [6, 8, 9, 13, 104, 105, 107, 109, 110, 111, 232, 355, 356, 358]}
    ops[e + 0x33010] = 'allowed'
    ops[e + 0x355E0] = 'unexpected peer'

    def hook(uc, addr, size, unused):
        nonlocal stopped, seen, accepts
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[addr]
        v = 0
        arg = lambda i: get(sp + 4 * i)
        if op == 232:
            assert arg(1) == record and arg(3) == 12
            uc.mem_write(arg(1), bytes(12))
            v = arg(1)
        elif op == 104:
            assert arg(1) == 0
            seq.append('create')
            v = 0x1E0004 if fault != 'create' else -1
        elif op == 105:
            assert arg(1) == 0x1E0004
            opt = arg(2)
            n = arg(4)
            value = int.from_bytes(uc.mem_read(arg(3), n), 'little')
            assert (opt, n, value) in [(4, 1, 1), (2, 8, 1000), (3, 8, 1000)]
            seq.append(f'option{opt}')
            v = -1 if fault == 'options' else 0
        elif op == 107:
            assert [arg(i) for i in [1, 2, 3]] == [0x1E0004, 0, 5703]
            seen += 1
            v = -1 if seen <= failures else 0
            seq.append('bind')
        elif op == 9:
            assert arg(1) in [100, 1000] and not arg(2)
            seq.append(f'sleep{arg(1)}')
        elif op == 6:
            assert [arg(i) for i in range(1, 5)] == [e + 0x354A0, record, 20480, 1]
            seq.append('admit')
            v = 0x40004 if fault != 'worker' else -1
        elif op == 109:
            assert arg(1) == 0x1E0004 and arg(2) == 1
            seq.append('listen')
        elif op == 110:
            assert arg(1) == 0x1E0004
            seq.append('accept')
            v = [0x80081000, 0x80080016, 0x1E0005][accepts]
            accepts += 1
            if accepts == 3:
                put(arg(2), 0x0100007F)
                put(arg(3), 5703)
                uc.mem_write(record + 8, b'\1')
        elif op == 'allowed':
            assert arg(1) == 0x0100007F and arg(2) == 0
            assert get(e + 0x597AC) == 0
            seq.append('reject')
            return  # Execute the actual null-table admission check.
        elif op in (13, 8):
            assert get(record + 8) & 255 == 1 and arg(1) == 0x40004
            seq.append('join' if op == 13 else 'destroy')
        elif op == 111:
            assert arg(1) in (0x1E0004, 0x1E0005)
            seq.append('close' if arg(1) == 0x1E0004 else 'drop')
        elif op == 355:
            stopped = True
            seq.append('fatal')
            u.emu_stop()
            return
        elif op == 356:
            seq.append('warn')
        elif op != 358:
            raise AssertionError(op)
        uc.reg_write(UC_X86_REG_EIP, arg(0))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, v & 0xFFFFFFFF)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(off):
        sp = stack + 58000
        put(sp, end)
        put(sp + 4, record)
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(e + off, end, count=800000)
        assert stopped or u.reg_read(UC_X86_REG_EIP) == end

    admissions = 0
    for failures in (0, 1, 2, 15, 16, 17, 31, 32, 33, 287, 288, 289, 299, 300, 301, 302, 303, 304, 305, 306):
        for fault in ('normal', 'options', 'worker', 'create'):
            seq = []
            seen = accepts = 0
            stopped = False
            put(e + 0x59748, 5703)
            call(0x35BC0)
            call(0x35A30)
            assert stopped == (fault in ('worker', 'create') or failures >= 305)
            assert seen == (0 if fault == 'create' else min(failures + 1, 305))
            assert seq.count('sleep1000') == max(0, seen - 1)
            if not stopped:
                assert seq[-3:] == ['option2', 'option3', 'admit']
                call(0x354A0)
                assert seq[-7:] == [
                    'listen',
                    'accept',
                    'accept',
                    'sleep100',
                    'accept',
                    'reject',
                    'drop',
                ], seq[-9:]
                u.mem_write(record + 8, b'\0')
                call(0x35BE0)
                call(0x35A00)
                assert seq[-3:] == ['join', 'destroy', 'close'] and get(record) == get(record + 4) == 0
            commands.append(f'B {failures} {fault}')
            expected.append(
                f"{int(not stopped)} {seen} {seq.count('sleep1000')} {sum(item.startswith('option') for item in seq)} {seq.count('drop')}"
            )
            admissions += int(not stopped)
    return h, admissions


def circle(root, commands, expected):
    # The internal config must have an actual type-21 memory reader. Without
    # it AVS falls back to a different node count and a 256-byte data slot.
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP, UC_X86_REG_EAX

    u, a, e, h, ex, arena, stack, end, put, get, cstr = map_pair(root)
    record = e + 0x59990
    ops = {
        ex[n]: n
        for n in [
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
            32,
            33,
            98,
            104,
            166,
            207,
            232,
            269,
            270,
            271,
            288,
            289,
            291,
            355,
            356,
            357,
            358,
        ]
    }
    u.mem_map(0x9000000, 0x600000)
    soft = b'MBR:J:A:A:2019121100'

    def hook(uc, addr, size, unused):
        nonlocal ptr, xml, iface, descriptor
        op = ops[addr]
        sp = uc.reg_read(UC_X86_REG_ESP)
        v = 0
        arg = lambda i: get(sp + 4 * i)
        if op == 166:
            xml = bytes(uc.mem_read(arg(1), 1024)).split(b'\0')[0].decode()
            assert [arg(i) for i in (2, 3, 5)] == [1024, 1, 2424]
            return
        elif op == 269:
            assert arg(1) == 21 and not arg(2)
            descriptor = arg(3)
            v = 0x2A0007
        elif op == 270:
            assert arg(1) == 0x2A0007
            descriptor = 0
        elif op == 271:
            assert arg(1) == 0x2A0007
            put(arg(2), descriptor)
            v = 1
        elif op == 232:
            assert arg(3) < 0x400000
            uc.mem_write(arg(1), bytes(arg(3)))
            v = arg(1)
        elif op == 207:
            assert cstr(arg(1)) == b'/env/profile/soft_id_code'
            uc.mem_write(arg(2), soft + b'\0')
            v = len(soft) + 1
        elif op in (288, 289):
            n = arg(1)
            v = ptr
            ptr += (n + 63) & ~63
            assert ptr < 0x9600000
            alloc[v] = n
            uc.mem_write(v, bytes(n))
            seq.append([op, n])
        elif op == 291:
            seq.append([op, alloc.pop(arg(1))])
        elif op == 15:
            v = 0x60004
            seq.append([op])
        elif op == 16:
            seq.append([op])
        elif op == 32:
            v = 0xA0004
            seq.append([op])
        elif op == 33:
            seq.append([op])
        elif op == 98:
            assert arg(1) == 7 and arg(3) == 224
            seq.append([op])
            iface = True
            if style == 'denied':
                v = 0x80080013
            else:
                uc.mem_write(arg(2), bytes(224))
                put(arg(2), 0x101 if style == 'loopback' else 1)
                put(arg(2) + 8, 0x0100007F)
                v = 28
        elif op in (355, 6, 104):
            raise RuntimeError('stop: ' + str(op))
        elif op == 356:
            logs.append(cstr(arg(2))[:95].decode('ascii', 'replace'))
        uc.reg_write(UC_X86_REG_EIP, arg(0))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, v & 0xFFFFFFFF)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(off):
        sp = stack + 58000
        put(sp, end)
        u.reg_write(UC_X86_REG_ESP, sp)
        try:
            u.emu_start(e + off, end, count=4000000)
        except Exception as exc:
            raise RuntimeError(f'Original EA3 circle error at {u.reg_read(UC_X86_REG_EIP):08X}') from exc
        assert u.reg_read(UC_X86_REG_EIP) == end

    descriptor = 0
    for style in ['denied', 'loopback', 'down']:
        for count, slots in ((1, 1), (20, 4), (16, 2), (37, 5)):
            ptr = 0x9000000
            alloc = {}
            seq = []
            logs = []
            xml = ''
            iface = False
            u.mem_write(e + 0x59680, bytes(216))
            put(e + 0x5968A, slots)
            put(e + 0x596E0, count | (5854 << 16))
            put(e + 0x596DC, 4000)
            u.mem_write(e + 0x596E6, b'MBR:J:A:A:-\0')
            call(0x34EF0)
            words = struct.unpack('<6I', u.mem_read(record, 24))
            assert words[:5] == (0, 0x100007F, 0, 0, 0)
            assert iface, (seq, logs)
            call(0x34E30)
            assert not alloc
            assert descriptor == 0
            commands.append(f'C {count} {slots} {style}')
            sizes = [str(-row[1] if row[0] == 291 else row[1]) for row in seq if row[0] in (288, 289, 291)]
            expected.append(xml.encode().hex() + ' ' + ','.join(sizes))


def filters(root, commands, expected):
    from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP, UC_X86_REG_EAX

    u, _, ea, _, _, arena, stack, end, _, _, _ = map_pair(root)
    tag = arena + 1024
    image = arena + 2048

    def call(off, *args):
        sp = stack + 58000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(args) + 1), end, *args))
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(ea + off, end, count=200000)
        assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    def parse(text, group):
        u.mem_write(tag, bytes(16))
        u.mem_write(image, bytes(80))
        u.mem_write(arena, group.encode() + b'\0')
        valid = call(0x2DD30, tag, arena) == 0
        u.mem_write(arena, text.encode() + b'\0')
        valid = valid and call(0x2E630, image, arena) == 0
        commands.append('F ' + (text.encode().hex() or '-') + ' ' + (group.encode().hex() or '-'))
        if not valid:
            expected.append('invalid')
            return
        result = call(0x2DFD0, image, tag) & 255
        expected.append(f'{u.mem_read(tag,16).hex()} {u.mem_read(image,80).hex()} {result}')

    active = 'MBR:J:A:A:2019121100:GRP'
    for group in [
        '',
        active,
        'MBR:J:A:A:20191211:GRP',
        'MBR:J:A:A:20191211X:GRP',
        'MBR:J:A:A:2019121100X:G',
        '123:W:V:Z:99999999:0.1_AZ01',
        'MBR:J:A:A:201912110:GRP',
        'xxx:J:A:D:20191211:M',
        '123:1:V:Z:12345678:F',
        'MBR:J:A:A:2019121100:',
        'MBR:J:A:A:2019121100:abcdef',
        'MBR:J:A:A:2019121100:123456789',
    ]:
        for pattern in ['-', 'MBR:J:A:A:-', '{MBR,123}:*:A:-', '*:*:*:*:*:*', '*:W:*:Z:99999999:0.*']:
            parse(pattern, group)
    for model, dest, spec, rev in itertools.product(
        ['MBR', 'ABC', '*', '{123,XYZ,MBR}'], ['J', '*', '{J,U,V}', 'Z'], ['A', '{X,A}', 'B'], ['A', '*', 'V']
    ):
        parse(f'{model}:{dest}:{spec}:{rev}:-', active)
    for date, part in itertools.product(
        [
            '*',
            '20191211',
            '=20191210',
            '<20191211',
            '<=20191211',
            '>20191211',
            '>=20191211',
            '[20191211,20261230]',
            '[20191212,20990101]',
        ],
        ['-', '*', 'GRP', 'GRP*', 'G*', 'G', 'GRP.X', 'GRPABC12', 'GRP1234*'],
    ):
        parse(f'MBR:J:A:A:{date}:{part}', active)
    for pattern in [
        '',
        '*',
        '--',
        'an invalid pattern',
        'MBR:',
        'MBR:*',
        'MBR:X:-',
        'MBR:J:A:-',
        'MBR:J:A:A:20191211',
        '*:*:*:*:20191:-',
        'MBR:J:A:A:*:abcdef',
        'MBR:J:A:A:*:012345678',
        '{ABC,DEF,GHI,JKL,MNO,PQR,STU,VWX}:J:-',
        '{ABC,DEF,GHI,JKL,MNO,PQR,STU,VWX,MBR}:J:-',
        'MBR:{J,U}:A:{B,C}:-',
        'MBR:J:A:A:[12345678]:-',
    ]:
        parse(pattern, active)


def main():
    if not __debug__:
        raise RuntimeError('Instruction assertions are required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / name).resolve())
        for name in ('dev', 'prop', 'modules', 'data')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    commands = []
    expected = []
    hashes, admitted = listener(args.game_root, commands, expected)
    bound = len(commands)
    circle(args.game_root, commands, expected)
    circles = len(commands) - bound
    filters(args.game_root, commands, expected)
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=75,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:180])
    actual = result.stdout.splitlines()
    assert len(actual) == len(commands) == len(expected), (len(actual), len(commands))
    for i, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            raise AssertionError(
                f'Cache peer case {i} differs: {commands[i][:112]} at column {next((j for j,(a,b) in enumerate(zip(left,right)) if a!=b),min(len(left),len(right)))}'
            )
    counts = dict(
        listener_cases=bound,
        admitted=admitted,
        circle_cases=circles,
        filter_cases=len(commands) - bound - circles,
        invalid_filters=expected.count('invalid'),
    )
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Original listener uses synthetic sockets, waits, task outcomes, and the original null-table rejection. Native batch uses a synthetic listener driver and real local AVS tasks. The original circle parser has memory, condition, lock and offline interface fixtures. No active discovery, peer data or backend requests.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS cache peer comparisons', counts)


if __name__ == '__main__':
    main()

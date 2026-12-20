"""Offline original-instruction checks for diagnostic ownership and EA3 status decisions."""

import argparse
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys
from verify_ea3_bootstrap import map_pair


def main():
    if not __debug__:
        raise RuntimeError('Instruction comparisons require assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / f).resolve())
        for f in ('dev', 'data', 'modules', 'prop')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, hashes, ex, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    # The original has synthetic, unconnected endpoints and never receives a
    # destination. The host test has no traffic API, only local resource leases.
    ops = {
        ex[k]: k
        for k in (3, 6, 8, 9, 13, 15, 16, 17, 18, 26, 47, 104, 111, 232, 288, 291, 355, 356, 357, 358, 359)
    }
    ops.update(
        {
            ea + 0x11AF0: 'absent',
            ea + 0x13540: 'keepalive',
            ea + 0x9AEC: 'selector',
            ea + 0xDA10: 'unexpected',
        }
    )
    commands = []
    expected = []
    client = arena + 4096
    diagnostic = ea + 0x59000
    status = ea + 0x56274
    mode = 'D'
    fatal = False
    visits = []
    stopped = []
    sockets = []
    allocated = {}
    block = 0
    stage = 0
    sleeping = False

    def hook(uc, addr, size, unused):
        nonlocal fatal, stage, block, sleeping
        op = ops[addr]
        sp = uc.reg_read(UC_X86_REG_ESP)

        def arg(i):
            return get(sp + 4 * i)

        value = 0
        if op == 'selector':
            visits.append(uc.reg_read(UC_X86_REG_EDX))
            return
        if op == 'absent':
            assert mode == 'D' and cstr(arg(1)) == b'traceroute'
            visits.append(0)
        elif op == 'keepalive':
            assert cstr(arg(1)) == b'server'
            value = 0x200004
        elif op == 232:
            assert arg(3) <= 4096
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op == 3:
            value = 1234
        elif op == 15:
            value = 0x60004
        elif op == 47:
            assert arg(1) == 1
            value = 1234567
            uc.reg_write(UC_X86_REG_EDX, 0)
        elif op == 288:
            assert arg(2) == 0 and arg(1) in (31, 20)
            value = block
            block += 64
            allocated[value] = arg(1)
            uc.mem_write(value, bytes(64))
        elif op == 291:
            if arg(1):
                allocated.pop(arg(1))
        elif op == 104:
            assert mode == 'D' and arg(1) == (2 if not sockets else 1)
            stage += 1
            if not enabled or len(sockets) >= count:
                value = -1
            else:
                value = 0x1E0004 + len(sockets)
                sockets.append(value)
        elif op == 6:
            assert arg(3) == 4096
            if mode == 'D':
                stage += 1
                assert [arg(1), arg(2), arg(4)] == [ea + 0x1EAE0, diagnostic, 2]
            else:
                assert [arg(1), arg(2), arg(4)] == [ea + 0x9640, client, 2]
            value = 0x40004
        elif op in (8, 13, 16, 111):
            stopped.append((op, arg(1)))
        elif op == 9:
            assert arg(2) == 0
            if mode == 'D':
                assert arg(1) == 100 and len(visits) <= 2
                if len(visits) == 2:
                    uc.mem_write(diagnostic + 44, b'\1')
            else:
                assert arg(1) == 500
                sleeping = True
                if mode == 'W':
                    uc.mem_write(status + 48, b'\1')
                else:
                    uc.emu_stop()
                    return
        elif op in (355, 359):
            fatal = True
            uc.emu_stop()
            return
        elif op in ('unexpected', 26):
            raise RuntimeError('Unexpected active EA3 operation')
        uc.reg_write(UC_X86_REG_EAX, value & 0xFFFFFFFF)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    for ptr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=ptr, end=ptr)

    def call(off, *params, eax=0, edx=0):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (1 + len(params)), end, *params))
        u.reg_write(UC_X86_REG_ESP, sp)
        u.reg_write(UC_X86_REG_EAX, eax)
        u.reg_write(UC_X86_REG_EDX, edx)
        try:
            u.emu_start(ea + off, end, count=500000)
        except Exception as err:
            raise RuntimeError(
                f'Original execution stopped at {u.reg_read(UC_X86_REG_EIP):08X} on case {len(commands)}'
            ) from err
        assert u.reg_read(UC_X86_REG_EIP) == end or fatal or (mode == 'S' and sleeping)
        return u.reg_read(UC_X86_REG_EAX)

    for enabled, count in itertools.product((0, 1), (0, 1, 2, 3, 8, 32)):
        block = arena + 8192
        stage = 0
        fatal = False
        allocated.clear()
        sockets.clear()
        stopped.clear()
        visits.clear()
        put(ea + 0x562C0, 0x60008)
        put(ea + 0x562C4, 0)
        for i in range(3):
            put(ea + 0x5630C + i * 4, ea + 0x5625C + i * 8)
            put(ea + 0x5625C + i * 8, 0)
        call(0x1FD80, client)
        assert fatal == (not enabled or count < 2)
        if not fatal:
            module = get(ea + 0x562C4)
            method = get(module + 16)
            assert cstr(get(module)) == b'traceroute' and cstr(get(method)) == b'send'
            assert not get(method + 16) and get(method + 20) == 0x10101
            assert struct.unpack('<8I', u.mem_read(diagnostic, 32)) == (
                client,
                0x40004,
                1234,
                4096,
                0,
                4,
                1000,
                3,
            )
            assert sorted(allocated.values()) == [20, 31]
            call(0x1EAE0, diagnostic)
            assert len(visits) == 2
            call(0x1FEB0)
            assert stopped == [(13, 0x40004), (8, 0x40004), (16, 0x60004), (111, 0x1E0005), (111, 0x1E0004)]
            call(0x10F60)
            assert not allocated
        commands.append(f'D {enabled} {count}')
        expected.append(f'{int(not fatal)} {stage}')
    counts = {'owner_cases': len(commands)}

    def decision(data, options):
        nonlocal mode, fatal, sleeping
        fatal = sleeping = False
        visits.clear()
        stopped.clear()
        u.mem_write(client, bytes(156))
        put(client + 4, client)
        put(ea + 0x56180, client)
        for i, x in zip((0, 6, 8), options):
            put(ea + 0x56190 + i * 4, x)
        values = list(options)
        for i, (present, state, detail) in enumerate(data):
            addr = arena + 12000 + i * 512
            put(client + 132 + 4 * i, addr if present else 0)
            put(addr + 36, state)
            put(addr + 40, detail)
            put(addr + 312, 0)
            values.extend([present, state, detail])
        put(arena, 0)
        mode = 'S'
        code = call(0x9900, eax=client, edx=arena)
        assert not fatal
        row = ' '.join(map(str, values))
        commands.append('S ' + row)
        if sleeping:
            expected.append(f'{visits[-1]} 0 0')
            return
        expected.append(f'-1 {code} {get(arena)}')
        mode = 'W'
        call(0xCFF0, eax=client)
        assert get(status + 8) == 0x200004 and get(status + 4) == 0x60004
        call(0x9640, client)
        assert sleeping and not fatal
        published = struct.unpack('<3I', u.mem_read(status + 12, 12))
        commands.append('W ' + row)
        expected.append(' '.join(map(str, (*published, get(client + 128) & 255))))
        call(0xAC60)
        assert stopped == [(13, 0x40004), (8, 0x40004), (16, 0x60004)]

    # Synthetic notices and errors only: no live response or server identity.
    for i in range(6):
        for state, reason in itertools.product(
            (0, 1, 2, 3, 4), [0, 1, 99, *range(100, 141), 5000, 0xFFFFFFFF]
        ):
            data = [(1, 3, 0)] * 6
            data[i] = (1, state, reason)
            decision(data, [1, 1, 1])
    for flags in itertools.product((0, 1), repeat=5):
        for reason in (0, 100, 128, 134, 139, 5000):
            data = [(1, 3, 0)] * 6
            data[2] = (flags[3], 1, reason)
            data[5] = (flags[4], 1, reason)
            decision(data, flags[:3])
    counts['status_decisions'] = sum(row.startswith('S ') for row in commands)
    counts['worker_publications'] = sum(row.startswith('W ') for row in commands)
    actual = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=90,
    )
    if actual.returncode:
        raise RuntimeError(actual.stderr[:200])
    rows = actual.stdout.splitlines()
    assert len(rows) == len(expected) == len(commands)
    for i, (left, right) in enumerate(zip(expected, rows)):
        if left != right:
            raise AssertionError(f'Offline status case {i}: {commands[i]} => {left} vs {right}')
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Original diagnostics and status startup with isolated allocators, handles, tasks, locks, clocks and synthetic machine notices. No destinations, probe traffic, server or network responses. Native local resources and status decision logic only.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS original diagnostic and status comparisons', counts)


if __name__ == '__main__':
    main()

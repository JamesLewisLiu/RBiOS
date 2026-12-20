"""Offline comparisons of original package timers, startup, list filtering and teardown."""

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
        raise RuntimeError('Instruction comparisons require assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / k).resolve())
        for k in ('dev', 'prop', 'modules', 'data')
    ):
        raise ValueError('Use a new report outside original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_ESP, UC_X86_REG_EIP

    u, avs, ea, hashes, ex, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    base = 0x9000000
    u.mem_map(base, 0x100000)
    owners = {}
    trace = []
    pools = []
    jobs = []
    stops = []
    commands = []
    expected = []
    machine = ea + 0x58020
    client = arena + 4096
    put(client + 116, 0x1234)
    ops = {
        ex[n]: n
        for n in (
            6,
            8,
            9,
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
            232,
            276,
            277,
            280,
            288,
            289,
            291,
            355,
            356,
            357,
            358,
        )
    }
    # Only decoded synthetic results: no XRPC serialization or network access.
    ops.update({ea + 0xC520: 'available', ea + 0xDA10: 'request'})
    address = base
    ms = 0
    fatal = False
    mode = 'timer'
    kinds = ''
    sleeps = 0
    replies = 0

    def hook(uc, pc, size, unused):
        nonlocal address, fatal, sleeps, replies, ms
        op = ops[pc]
        sp = uc.reg_read(UC_X86_REG_ESP)

        def arg(i):
            return get(sp + i * 4)

        value = 0
        if op in (288, 289):
            n = arg(1)
            if op == 288:
                assert arg(2) == 0
            assert 0 < n < 0x80000
            value = address
            address += (n + 63) & ~63
            assert address < base + 0x100000
            owners[value] = n
            trace.append(('alloc', n))
            uc.mem_write(value, bytes(n))
        elif op == 291:
            if arg(1):
                trace.append(('free', owners.pop(arg(1))))
        elif op == 232:
            assert arg(3) < 0x80000
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op == 47:
            assert arg(1) == 1
            value = ms & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, ms >> 32)
        elif op == 15:
            value = 0x60004
        elif op == 24:
            value = 0xC0004
        elif op == 276:
            assert arg(1) in owners and arg(4) == 16
            pools.append((arg(2), arg(3)))
            value = 0x20003 + len(pools)
        elif op == 280:
            assert arg(1) in (0x20004, 0x20005) and arg(2) == 9
            put(arg(3), 0)
        elif op == 6:
            assert arg(2) == machine and arg(4) == 2
            jobs.append((arg(1) - ea, arg(3)))
            value = 0x40003 + len(jobs)
        elif op in (8, 13, 26, 25, 277):
            stops.append((op, arg(1)))
        elif op == 'available':
            assert cstr(arg(1)) == b'package' and not arg(2)
            value = int(mode == 'list')
        elif op == 'request':
            assert arg(1) == 0x1234
            if mode == 'list':
                assert (
                    cstr(arg(2)) == b'package.list' and not arg(5) and cstr(arg(6)) == b'all' and arg(8) == 10
                )
                replies += 1
                if kinds == 'error':
                    value = -1
                else:
                    put(arg(4), 0)
                    rows = kinds if kinds != 'empty' else ''
                    put(arg(3) + 16, len(rows))
                    for i, key in enumerate(rows):
                        block = bytearray(604)
                        block[0] = i + 1
                        block[-1] = 254 - i
                        label = {'a': b'md5', 'b': b'MD5', 'c': b'mD5', 'd': b'md51', 'e': b'other'}[key]
                        block[548 : 548 + len(label)] = label
                        uc.mem_write(arg(7) + 604 * i, bytes(block))
            else:
                assert mode == 'download' and cstr(arg(2)) == b'dlstatus.progress' and not arg(5)
                replies += 1
                value = -1
        elif op == 27:
            assert arg(1) == 0xC0004 and arg(2) == 0xFFFFFFFF and arg(3) == 1
            if mode == 'idle':
                assert arg(5) == 100 and arg(6) == 0
            uc.mem_write(machine + 20, b'\1')
        elif op == 9:
            assert mode == 'download' and arg(1) == 100 and not arg(2)
            sleeps += 1
            if sleeps == 1:
                ms += 3600000
            elif sleeps == 2:
                uc.mem_write(machine + 20, b'\1')
            else:
                raise AssertionError('Unexpected download waits')
        elif op == 355:
            fatal = True
            uc.emu_stop()
            return
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, value & 0xFFFFFFFF)

    for pc in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)

    def call(off, *argv):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (1 + len(argv)), end, *argv))
        u.reg_write(UC_X86_REG_ESP, sp)
        try:
            u.emu_start(ea + off, end, count=1000000)
        except Exception as err:
            raise RuntimeError(
                f'Package comparison failed at {u.reg_read(UC_X86_REG_EIP):08X} for {off:08X}'
            ) from err
        assert fatal or u.reg_read(UC_X86_REG_EIP) == end, (hex(u.reg_read(UC_X86_REG_EIP)), hex(off))
        return u.reg_read(UC_X86_REG_EAX)

    def reset():
        nonlocal address, fatal, ms, replies, sleeps
        assert not owners
        address = base
        fatal = False
        ms = 1700000000123
        replies = sleeps = 0
        for group in (trace, pools, jobs, stops):
            group.clear()

    def timerState(ptr):
        data = u.mem_read(ptr, 20).hex()
        eligible = call(0x15E70, ptr) & 255
        delay = call(0x15E30, ptr) | (u.reg_read(UC_X86_REG_EDX) << 32)
        return f'{data} {eligible} {delay}'

    rnd = random.Random(20191211)
    for name, cycle, strict, immediate, start in itertools.product(
        ('pkglist', 'pkglist-download-all-check', 'pkglist-download-all-progress', 'fixture'),
        (1, 10, 15, 16, 17, 180, 1800, 60000, 2147483647),
        (0, 1),
        (0, 1),
        (0, 999, 1700000000123, 4294967295000, 4294967296999),
    ):
        reset()
        seed = rnd.randrange(65536)
        put(ea + 0x5782C, seed)
        ms = start
        u.mem_write(arena, name.encode() + b'\0')
        ptr = call(0x16070, arena, cycle, strict, immediate)
        assert owners == {ptr: 20}
        row = [timerState(ptr)]
        ms = later = ms + rnd.randrange(120000)
        call(0x15EB0, ptr)
        row.append(timerState(ptr))
        updated = rnd.choice([0, 1, 10, 20, 300, 1800, 2147483647])
        ms = probe = ms + rnd.randrange(900000)
        call(0x16180, ptr, updated)
        row.append(timerState(ptr))
        call(0x16050, ptr)
        assert not owners and not any(u.mem_read(ptr, 20))
        commands.append(f'B {name} {seed} {cycle} {strict} {immediate} {start} {later} {updated} {probe}')
        expected.append(' '.join(row))
    counts = {'timer_sequences': len(commands)}

    def launch(files, opened, entries, period):
        reset()
        put(ea + 0x59728, period)
        put(ea + 0x59688, files | (opened << 16))
        put(ea + 0x59732, entries)
        put(ea + 0x562C0, 0x60070)
        put(ea + 0x562C4, 0)
        for i in range(3):
            put(ea + 0x5630C + i * 4, ea + 0x5625C + i * 8)
            put(ea + 0x5625C + i * 8, 0)
        call(0x19500, client)
        module = get(ea + 0x562C4)
        assert cstr(get(module)) == b'dlstatus' and not any(u.mem_read(module + 20, 2))
        table = get(module + 16)
        assert [cstr(get(table + i * 28)) for i in range(2)] == [b'done', b'progress']
        assert not get(table + 56)
        assert fatal == (not period)
        if not fatal:
            assert get(machine) == client and pools == [(16, files), (620, opened)]
            assert jobs == [(0x18E70, 4096), (0x16E20, 16384)]
            assert get(machine + 24) == get(machine + 32) == 0xFFFFFFFF
            assert get(machine + 40) == machine + 24 and get(machine + 44) == machine + 32
            assert not get(machine + 48)

    def cleanup():
        if not fatal:
            call(0x191E0, 0)
            assert stops == [
                (13, 0x40005),
                (8, 0x40005),
                (26, 0xC0004),
                (13, 0x40004),
                (8, 0x40004),
                (25, 0xC0004),
                (277, 0x20005),
                (277, 0x20004),
            ], stops
        call(0x10F60)
        assert not owners

    for files, opened, entries, period in itertools.product(
        (1, 2, 9, 10, 17, 33), (1, 4), (1, 10, 34), (0, 1800)
    ):
        launch(files, opened, entries, period)
        commands.append(f'O {files} {opened} {entries} {period}')
        if fatal:
            expected.append('rejected')
        else:
            mode = 'idle'
            call(0x18E70, machine)
            u.mem_write(machine + 20, b'\0')
            u.mem_write(ea + 0x596D7, b'\1')
            mode = 'download'
            call(0x16E20, machine)
            assert replies == 1 and sleeps == 2
            requests = [n for kind, n in trace if kind == 'alloc']
            assert requests[0] == 34 and len(requests) == 10, requests
            expected.append(' '.join(map(str, requests[1:6] + sorted(requests[6:]) + [-1, 0])))
        cleanup()
    counts['owner_cases'] = len(commands) - counts['timer_sequences']
    samples = ['error', 'empty', 'a', 'b', 'c', 'd', 'e', 'abcde', 'dabce', 'aabbbdddaa']
    for n in range(1, 11):
        for _ in range(6):
            samples.append(''.join(rnd.choice('abcde') for _ in range(n)))
    for kinds in samples:
        launch(10, 4, 10, 1800)
        mode = 'list'
        call(0x18E70, machine)
        assert replies == 1
        page = get(machine + 40)
        count = struct.unpack('<i', u.mem_read(page, 4))[0]
        items = [u.mem_read(get(page + 4) + 604 * i, 1)[0] for i in range(count)]
        expected.append(' '.join(map(str, [count, get(machine + 48), int(kinds == 'error'), *items])))
        commands.append('L ' + kinds)
        cleanup()
    counts['list_cases'] = len(samples)
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=120,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:220])
    actual = result.stdout.splitlines()
    assert len(expected) == len(actual) == len(commands)
    for i, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            raise AssertionError(
                f'Package comparison {i} differs: {commands[i]} {left[:160]} vs {right[:160]}'
            )
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Original timers, dlstatus registration, worker setup and isolated list/idle/download branches. Descriptor, scheduling, clock and decoded reply boundaries are fixtures. No external connection, transmission, package file or original cabinet write.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS EA3 package comparisons', counts)


if __name__ == '__main__':
    main()

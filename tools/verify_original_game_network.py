"""Compare the local MBR network boot caller with in-memory AVS and socket adapters only."""

import argparse
import hashlib
import json
import itertools
from pathlib import Path
import struct
import subprocess
import sys


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / k).resolve())
        for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the cabinet')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EIP as EIP,
        UC_X86_REG_EAX as EAX,
        UC_X86_REG_ESP as ESP,
        UC_X86_REG_EBX as EBX,
    )
    import pefile

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    hashes = {
        'reflecbeat.dll': 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8',
        'libavs-win32.dll': 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91',
    }
    avs = 0x18000000
    for base, (name, digest) in zip((0x10000000, avs), hashes.items()):
        data = (args.game_root / 'modules' / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest
        pe = pefile.PE(data=data)
        image = pe.get_memory_mapped_image(ImageBase=base)
        u.mem_map(base, (len(image) + 4095) & ~4095)
        u.mem_write(base, image)
        if base == avs:
            export = {s.ordinal: base + s.address for s in pe.DIRECTORY_ENTRY_EXPORT.symbols}
    u.mem_map(0, 4096)
    u.mem_map(0x60000000, 0x100000)
    stack = 0x600D0000
    end = 0x600F0000
    heap = 0x60001000

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    ops = {
        0x1002F35D: 'allocate',
        0x1002F337: 'free',
        0x1003005B: 'atexit',
        0x10033A90: 'memset',
        0x1005A960: 'pair',
        0x1007DD37: 'publication',
        0x1007A1D0: 'endpoints',
        export[98]: 'interface',
    }
    for mod in pefile.PE(str(args.game_root / 'modules/reflecbeat.dll')).DIRECTORY_ENTRY_IMPORT:
        if mod.dll == b'libavs-win32.dll':
            for imp in mod.imports:
                if imp.ordinal in (230, 260, 114):
                    put(imp.address, export[imp.ordinal])
    for iat, k in [(0x101896EC, 98), (0x101896F8, 228), (0x10189724, 232)]:
        put(iat, export[k])
    for i, (iat, op) in enumerate(
        [
            (0x10189220, 'enter'),
            (0x1018921C, 'leave'),
            (0x101891F0, 'unlock'),
            (0x101891F4, 'lock'),
            (0x101891FC, 'tick'),
            (0x10189528, 'facility'),
            (0x10189644, 'open'),
            (0x1018964C, 'bind'),
            (0x10189640, 'option'),
            (0x10189650, 'listen'),
            (0x10189648, 'close'),
            (0x10189200, 'compare_exchange'),
        ]
    ):
        ptr = end + 16 * i + 16
        ops[ptr] = op
        put(iat, ptr)

    def hook(uc, addr, size, unused):
        nonlocal cursor, calls, locks, ticks, unlocks
        sp = uc.reg_read(ESP)
        arg = lambda i: get(sp + 4 * i)
        v = 0
        pop = 0
        op = ops[addr]
        if op == 'allocate':
            n = arg(1)
            assert 0 < n < 20000
            v = cursor
            cursor += (n + 31) & ~15
            assert cursor < stack - 0x10000
            blocks.append((v, n))
            uc.mem_write(v, bytes(n))
        elif op == 'free':
            assert not arg(1) or arg(1) in {b for b, n in blocks}
            released.add(arg(1))
        elif op == 'compare_exchange':
            assert arg(1) == get(0x12477E88) + 4176 and (arg(2), arg(3)) == (1, 0)
            v = get(arg(1))
            if v == arg(3):
                put(arg(1), arg(2))
            pop = 12
        elif op == 'memset':
            assert arg(2) == 0 and arg(3) <= 16384
            v = arg(1)
            uc.mem_write(v, bytes(arg(3)))
        elif op == 'lock':
            locks += 1
            pop = 4
            assert arg(1) == blocks[-3][0] + 32
        elif op in ('enter', 'leave'):
            assert arg(1) in {addr + 32 for addr, n in blocks if n == 56}
            if op == 'enter':
                held.append(arg(1))
            else:
                assert held.pop() == arg(1)
            pop = 4
        elif op == 'unlock':
            assert arg(1) not in held
            unlocks += 1
            pop = 4
        elif op in ('atexit', 'log'):
            pass
        elif op == 'interface':
            trace.append(f'A{arg(1)}:{arg(3)}')
            if miss != arg(1) + 1:
                return
        elif op == 'pair' or op == 'publication':
            return
        elif op == 'endpoints':
            trace.append('E')
            return
        elif op == 'tick':
            v = 0x1234ABCD + ticks * 0x102
            ticks += 1
        elif op == 'facility':
            name = bytes(u.mem_read(arg(2), 40)).split(b'\0')[0]
            i = [b'portfw/privateport', b'portfw/globalip', b'portfw/globalport'].index(name)
            assert arg(1) == [6, 9, 6][i] and arg(4) == [2, 4, 2][i]
            trace.append(f'F{i}')
            v = -1
            if facility & (1 << i):
                v = arg(4)
                uc.mem_write(
                    arg(3), [struct.pack('<H', 1255), bytes([192, 0, 2, 99]), struct.pack('<H', 4221)][i]
                )
        elif op == 'close':
            trace.append(f'C{arg(1)}')
        elif op in ('open', 'bind', 'option', 'listen'):
            calls += 1
            if op == 'open':
                trace.append(f'O{arg(1)}')
                v = 10 + arg(1)
            if op == 'bind':
                trace.append(f'B{arg(1)}')
                assert not arg(2) and arg(3) == 5700
            if op == 'option':
                trace.append(f'P{arg(1)}:{arg(2)}')
                assert arg(4) == 1 and u.mem_read(arg(3), 1)[0] == 1
            if op == 'listen':
                trace.append(f'L{arg(1)}')
                assert arg(2) == 16
            if calls == fail:
                v = -1
        else:
            raise AssertionError(op)
        uc.reg_write(EAX, v & 0xFFFFFFFF)
        uc.reg_write(ESP, sp + 4 + pop)
        uc.reg_write(EIP, get(sp))

    for addr in (export[356], export[357], export[358]):
        ops[addr] = 'log'
    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(pc, *args):
        put(stack, end)
        u.reg_write(ESP, stack)
        for i, n in enumerate(args, 1):
            put(stack + i * 4, n)
        try:
            u.emu_start(pc, end, count=500000)
        except Exception as exc:
            raise RuntimeError(
                f'{pc:08X}: stop at {u.reg_read(EIP):08X}; {trace[-5:]}, blocks {[n for _,n in blocks][-9:]}'
            ) from exc
        assert u.reg_read(EIP) == end
        return u.reg_read(EAX) & 255

    def sparse(data):
        return str(len(data)) + ''.join(f',{i}:{n}' for i, n in enumerate(data) if n)

    def payload(ptr, size, links=()):
        data = u.mem_read(ptr, size)
        for off in links:
            assert get(ptr + off) in {addr for addr, _ in blocks}
            data[off : off + 4] = bytes(4)
        return sparse(data)

    # Observe AVS sendto only with a null socket descriptor. Run its real
    # descriptor error path; no host transport or receive path is provided.
    packets, results, ticks_expected = [], [], []

    def packet(uc, pc, size, ctx):
        sp = uc.reg_read(ESP)
        assert get(sp + 4) == 0 and get(sp + 12) == 10 and get(sp + 16) == get(sp + 20) == 0
        packets.append(bytes(uc.mem_read(get(sp + 8), 10)))

    u.hook_add(UC_HOOK_CODE, packet, begin=export[114], end=export[114])

    def send_result(uc, pc, size, ctx):
        results.append(struct.unpack('<i', struct.pack('<I', uc.reg_read(EAX)))[0])

    u.hook_add(UC_HOOK_CODE, send_result, begin=0x100592CD, end=0x100592CD)
    total = returned = forwarded = 0
    expected = []
    commands = []
    # Test all call-site refusals and facility field combinations. All socket
    # operations remain memory fixtures. Only documentation addresses appear.
    samples = list(itertools.product(range(3), [0], range(8), range(9), [0]))
    samples += list(itertools.product((1, 2), range(1, 5), range(8), [0], [0, 1, 3, 4]))
    for number, mode, facility, fail, miss in samples:
        cursor = heap
        blocks = []
        released = set()
        held = []
        calls = locks = ticks = unlocks = 0
        trace = []
        u.mem_write(0x12477E60, bytes(0x40))
        u.mem_write(0x1249F8E8, bytes(0x4400))
        put(0, 0)
        put(avs + 0x7C9A0, 0x60000800)
        put(avs + 0x7CF78, number)
        for i in range(number):
            row = avs + 0x7CF00 + i * 28
            u.mem_write(row, bytes(28))
            u.mem_write(row + 8, bytes([192, 0, 2, i + 10, 255, 255, 255, 0, 192, 0, 2, 255]))
            if (mode == 1 and not i) or mode == 3:
                u.mem_write(row + 8, bytes(4))
            if (mode == 2 and not i) or (mode == 4 and i):
                u.mem_write(row + 8, bytes([169, 254]))
        for pc in (0x10187BC0, 0x10188430, 0x10188450, 0x10188470):
            call(pc)
        result = call(0x1007DC80)
        assert locks == 4 and get(0x124A3C14) == 12 and get(0x124A3C3C) == 8
        slots = get(0x1249F91C)
        assert slots in (0, 16)
        sizes = [n for _, n in blocks]
        line = [result, ticks, locks, slots, len(blocks), sum(sizes), *sizes]
        main_record = get(0x12477E84)
        endpoints = get(0x12477E88)
        assert bool(endpoints) == bool(result)
        for j, (ptr, n) in enumerate(blocks[31 + slots : 31 + slots + 20]):
            assert n == 24 and get(ptr + 12) == 0x52424D + ((j if j < 12 else j - 12) << 24)
            assert get(ptr + 16) == get(0x102938B4 + 4 * j)
            line.append(get(ptr + 16))
        line.append(payload(main_record, 13376, [12944, 12968, 13276, 13324, 13348]))
        line.append(payload(get(0x12477E60), 2768))
        line.append(payload(0x1249F8F0, 4))
        for i in range(slots):
            line.append(payload(0x1249F978 + 1064 * i, 1064))
        if result:
            line.append(payload(endpoints, 4184, [4120]))
        assert not call(0x1007DC80) and len(blocks) == len(sizes)
        if not (number or mode or facility or fail or miss):
            startup_trace = trace.copy()
            for frame in range(6):
                call(0x100A1FA0, 0x1249841C)
                call(0x1007B480)
                previous = len(blocks)
                call(0x1005A130)
                assert [n for _, n in blocks[previous:]] == [4, 12]
                assert all(ptr in released for ptr, n in blocks[previous:])
                call(0x100590A0)
                call(0x1007A8A0)
                late = get(0x12477E88)
                u.reg_write(EBX, late)
                call(0x1007A630)
                if frame == 3:
                    # TEST's local session reset: no active connection to release.
                    assert not get(main_record + 12888)
                    call(0x1007C100)
                assert len(packets) == 1 and get(main_record + 13356) == 36000 - frame
                assert results == [-2146959351]
                retained = [size for ptr, size in blocks if ptr not in released]
                ticks_expected.append(
                    ' '.join(
                        map(
                            str,
                            [
                                len(retained),
                                sum(retained),
                                results[0],
                                sparse(packets[0]),
                                payload(main_record, 13376, [12944, 12968, 13276, 13324, 13348]),
                                payload(get(0x12477E60), 2768),
                                payload(late, 4184, [4120]),
                            ],
                        )
                    )
                )
            trace = startup_trace
        call(0x1007C650)
        assert not get(0x12477E84) and unlocks == 4 and not held
        commands.append(f'{number} {mode} {facility} {fail} {miss}')
        expected.append(' '.join(map(str, line + trace)))
        total += 1
        returned += result
        forwarded += int(ticks == 4)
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
                    raise AssertionError(f'Network case {commands[i]} field {col}: {a[:350]} != {b[:350]}')
            raise AssertionError(f'case {i} field count {len(ref.split())} versus {len(native.split())}')
    ticks_actual = subprocess.check_output(
        [str(args.executable), '--offline'], text=True, timeout=15
    ).splitlines()
    assert len(ticks_expected) == 6
    for k, (actual, expected) in enumerate(zip(ticks_actual, ticks_expected, strict=True)):
        assert actual == expected, (k, actual[:300], expected[:300])
    checks = []
    selector_expected = []
    miss = 0
    # Ordinal 98 must return a byte length, not the number of records.
    for number, selector, capacity in itertools.product(
        range(5), range(8), (0, 1, 2, 4, 6, 8, 16, 28, 64, 112)
    ):
        put(avs + 0x7CF78, number)
        u.mem_write(avs + 0x7CF00, bytes(range(1, 113)))
        u.mem_write(heap, b'Z' * 112)
        call(export[98], selector, heap, capacity)
        rc = struct.unpack('<i', struct.pack('<I', u.reg_read(EAX)))[0]
        checks.append(f'{number} {selector} {capacity}')
        selector_expected.append(f'{rc} ' + payload(heap, 112))
    selectors = subprocess.run(
        [str(args.executable), '--selectors'],
        input='\n'.join(checks) + '\n',
        text=True,
        capture_output=True,
        check=True,
        timeout=30,
    ).stdout.splitlines()
    assert len(selectors) == len(checks)
    for i, (a, b) in enumerate(zip(selector_expected, selectors)):
        if a != b:
            raise AssertionError(f'Interface {checks[i]} : {a[:80]} vs {b[:80]}')
    counts = dict(
        selectors=len(checks),
        cases=total,
        initialized=returned,
        unavailable=total - returned,
        endpoint_fields=forwarded,
        bindings=20,
        offline_ticks=len(ticks_expected),
        rejected_heartbeats=len(packets),
    )
    report = dict(
        status='passed',
        hashes=hashes,
        **counts,
        limits='Initialization, offline heartbeat framing, inactive queues, endpoint refresh and AVS interface selectors. Allocation, critical sections, socket setup, ticks and EA3 facility are isolated. No live data, credentials, session or external connection.',
    )
    with args.report.open('x', encoding='utf8') as file:
        json.dump(report, file, indent=2)
        file.write('\n')
    print('PASS original game network comparisons', counts)


if __name__ == '__main__':
    main()

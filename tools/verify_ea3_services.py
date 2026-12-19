"""Compare AVS event/string primitives and EA3 service-list and msgbuf owners, offline."""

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
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / f).resolve())
        for f in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Report must have a fresh path outside original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_ECX,
        UC_X86_REG_EDX,
        UC_X86_REG_EIP,
        UC_X86_REG_ESP,
    )

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    rng = random.Random(0x120F0)

    def call(address, *args, eax=0, edx=0, ecx=0):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (1 + len(args)), end, *args))
        for reg, value in (
            (UC_X86_REG_EAX, eax),
            (UC_X86_REG_ECX, ecx),
            (UC_X86_REG_EDX, edx),
            (UC_X86_REG_ESP, sp),
        ):
            u.reg_write(reg, value)
        try:
            u.emu_start(address, end, count=1000000)
        except Exception as e:
            raise RuntimeError(f'Stopped at {u.reg_read(UC_X86_REG_EIP):08X} from {address:08X}') from e
        assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    def signed(v):
        return v - 0x100000000 if v & 0x80000000 else v

    commands, expected = [], []
    bits = [0, 1, 2, 3, 4, 7, 0x80000000, 0x7FFFFFFF, 0xFFFFFFF0, 0xFFFFFFFF]
    for pending, mask, mode in itertools.product(bits, bits, [0, 1, 0x10, 0x11, 0x80, 0xFF]):
        put(arena + 20, pending)
        ret = call(avs + 0x3F7F0, eax=arena, edx=mask, ecx=mode)
        commands.append(f'E {pending} {mask} {mode}')
        expected.append(f'{ret} {get(arena+20)}')
    counts = {'event_masks': len(commands)}
    insertions = 0
    for size in [24, 25, 26, 30, 32, 40, 64, 128, 256, 1024, 2048]:
        for seq in [
            [0, 1, 2, 8, 16, 32],
            [max(0, size - 25), 1],
            [size - 24, 3],
            [size - 23, 0],
            [6, 4, 15, 17, 175, 38],
            [11] * 32,
        ]:
            u.mem_write(arena, bytes(4096))
            assert call(avs + 0x21090, arena, size) == arena
            row = ''
            for length in seq:
                contents = b'X' * length + b'\0'
                u.mem_write(arena + 8192, contents)
                result = signed(call(avs + 0x21010, arena, arena + 8192))
                insertions += 1
                if result >= 0:
                    location = get(arena + 16 + 4 * result)
                    assert bytes(u.mem_read(location, len(contents))) == contents
                    assert get(arena + 20 + 4 * result) == 0
                row += f'{result},{get(arena+4)},{get(arena+8)};'
            commands.append('B ' + ' '.join(map(str, [size, *seq])))
            expected.append(row)
    counts['string_sequences'] = len(commands) - sum(counts.values())
    hosts = [
        '',
        'a.invalid',
        '1a.example',
        'site.invalid',
        '1.2.3',
        '1.2.3.',
        '1..3.',
        '127.0.0.1',
        '0.0.0.0',
        '255.255.255.255',
        '001.02.3.4',
        '256.2.3.4',
    ]
    hosts.extend('1.2.' + chr(i) + '.4' for i in range(33, 127))
    hosts.extend('.'.join(str(rng.randrange(300)) for _ in range(4)) for i in range(128))
    for name in hosts:
        u.mem_write(arena, name.encode() + b'\0')
        put(arena + 512, 0)
        status = signed(call(avs + 0x3AA20, eax=arena + 512, edx=arena))
        commands.append('A ' + name)
        expected.append(f'{status} {get(arena+512) if status>0 else 0}')
    counts['address_cases'] = len(commands) - sum(counts.values())

    # Keep the original numeric parser. Only the named-host cache boundary is
    # replaced, and always reports unavailable. No external import is mapped.
    put(avs + 0x7C9A0, arena + 3800)
    calls = []
    delays = []
    freed = []
    ordinals = {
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
            39,
            40,
            41,
            276,
            277,
            288,
            289,
            291,
            355,
            356,
            357,
            358,
        )
    }
    ordinals[avs + 0x11090] = 'memset'
    ordinals[avs + 0x57B20] = 'cache'

    def hook(uc, address, size, unused):
        op = ordinals[address]
        sp = uc.reg_read(UC_X86_REG_ESP)

        def arg(i):
            return get(sp + i * 4)

        value = 0
        if op == 'memset':
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
        elif op == 'cache':
            assert arg(2) == 1
        elif op == 355:
            raise AssertionError('EA3 fatal branch')
        elif op == 27:
            assert [arg(i) for i in (1, 2, 3)] == [0xC0005, 0xFFFFFFFF, 1]
            delays.append(arg(5) | (arg(6) << 32))
            if len(delays) > 8:
                u.mem_write(ea + 0x56A1D, b'\x01')
            put(arg(4), 1 if len(delays) == 1 else 2)
        elif op not in (356, 357, 358):
            calls.append(op)
            if op == 289:
                assert arg(1) == 4096
                value = arena + 4096
            elif op == 288:
                assert arg(2) == 0
                if joined and arg(1) == 8232:
                    value = arena + 24000 if allow_buffer else 0
                else:
                    assert arg(1) == (8232 if message else 40 * notifiers + 36)
                    value = arena + 12288
            elif op == 276:
                assert [arg(i) for i in range(2, 5)] == [28, notifiers, 8]
            elif op == 6:
                assert [arg(i) for i in range(1, 5)] == [ea + 0x117B0, 0, 4096, 2]
            elif op == 39:
                assert arg(1) == ea + 0x11790 and arg(2) == 0
            elif op == 41:
                assert arg(2) == 3600000 and arg(3) == 0
            elif op == 291:
                freed.append(arg(1))
            elif op == 26:
                assert arg(2) == (2 if expiring else 1)
            value = {15: 0x60004, 24: 0xC0005, 276: 0x20006, 6: 0x40007, 39: 0x100008}.get(op, value)
            if op in (288, 289) and value:
                uc.mem_write(value, bytes(arg(1)))
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, value)

    joined = False
    allow_buffer = True
    route_inputs = []

    def collect_route(uc, address, size, unused):
        sp = uc.reg_read(UC_X86_REG_ESP)
        # Observe the owner argument and local index, then return before any
        # scheduled action. Indexes 28..30 take their own special dispatcher.
        route_inputs.append((get(sp + 4), get(sp + 8)))
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    u.hook_add(UC_HOOK_CODE, collect_route, begin=ea + 0x25F00, end=ea + 0x25F00)
    for at in ordinals:
        u.hook_add(UC_HOOK_CODE, hook, begin=at, end=at)
    message = False
    for url, notifiers, enabled in itertools.product(
        (
            b'http://host.invalid/',
            b'https://site.invalid:8443/service/',
            b'http://bad_host/',
            b'http://127.0.0.1:123/path?a=b',
            b'http://0.0.0.0/',
            b'http://256.0.0.1/',
        ),
        (1, 8, 255),
        (0, 1),
    ):
        calls.clear()
        freed.clear()
        delays.clear()
        expiring = False
        u.mem_write(arena, url + b'\0')
        call(ea + 0x120F0, 2048, arena, notifiers, enabled)
        assert calls == [15, 24, 289, 288, 276, 17, 26, 18, 6, 39, 41]
        ptr = get(ea + 0x56964)
        assert ptr == ea + 0x5665C and get(ea + 0x56968) == ea + 0x56354
        n = get(ptr + 4)
        assert n in (0, 1)
        row = [get(ea + 0x5696C) & 255, n, get(get(ptr) + 4), 4096 + ((40 * notifiers + 36 + 63) & ~63)]
        if n:
            row.extend(cstr(get(ptr + 8 + 4 * i)).decode('ascii') for i in range(4))
            row.extend([get(ptr + 24), get(ptr + 28) & 65535])
        call(ea + 0x117B0)
        assert len(delays) == 9 and not delays[0]
        row.extend(delays[1:])
        calls.clear()
        expiring = True
        call(ea + 0x11790)
        expiring = False
        call(ea + 0x11CB0)
        assert calls == [26, 40, 26, 13, 8, 277, 291, 291, 25, 16] and freed == [arena + 12288, arena + 4096]
        commands.append(f'L {url.decode()} {notifiers} {enabled}')
        expected.append(' '.join(map(str, row)))
    counts['service_list_cases'] = len(commands) - sum(counts.values())
    message = True
    for run in range(40):
        calls.clear()
        freed.clear()
        parts = ['M']
        row = ''
        assert call(ea + 0x27070, 4096) == 0
        ptr = get(ea + 0x59540)
        assert ptr == arena + 12288 and get(ptr + 36) == 0x60004
        for i in range(4):
            publish = rng.randrange(2)
            seq = [(rng.randrange(32), rng.randrange(512)) for _ in range(rng.randrange(22))]
            if i == 0:
                seq = [(0, 4055 + run % 8), (2, 1)]
            parts.extend([publish, len(seq)])
            row += '['
            assert call(ea + 0x27020) == 0
            for index, (name, length) in enumerate(seq):
                parts.extend([name, length])
                u.mem_write(arena + 28000, b'K' * name + b'\0')
                u.mem_write(arena + 30000, b'V' * length + b'\0')
                row += str(int(call(ea + 0x26EE0, arena + 28000, index, index + 9, arena + 30000) == 0))
            call(ea + 0x26FB0, publish)
            active = get(ptr + 32)
            pages = [get(ptr), get(ptr + 16)]
            row += (
                ']'
                + ','.join(map(str, [active, *[get(page + off) for page in pages for off in (8, 12)]]))
                + ':'
            )
            item = get(ptr + 16 * active + 4)
            while item:
                key = bytes(u.mem_read(get(item + 4), 64)).split(b'\0')[0]
                text = bytes(u.mem_read(get(item + 8), 4096)).split(b'\0')[0]
                row += f'{len(key)},{len(text)},{get(item+12)},{get(item+16)};'
                item = get(item)
        call(ea + 0x27050)
        assert not get(ea + 0x59540) and freed == [ptr]
        commands.append(' '.join(map(str, parts)))
        expected.append(row)
    counts['message_sequences'] = len(commands) - sum(counts.values())
    # Execute the contiguous caller from service-list argument setup to
    # keepalive entry. The two preceding life cycles were also tested above.
    from unicorn.x86_const import UC_X86_REG_EBP, UC_X86_REG_EBX

    joined = True
    message = False
    expiring = False
    for notifiers, allow_buffer in itertools.product((1, 8, 255), (False, True)):
        calls.clear()
        freed.clear()
        finalizers = call(avs + 0x24790, arena + 38000, 272, 32)
        put(ea + 0x56234, finalizers)
        u.mem_write(arena, b'http://fixture.invalid/\0')
        u.mem_write(ea + 0x561B4, bytes(32 * 4))
        frame = stack + 59000
        put(frame + 24, notifiers)
        put(frame + 28, 1)
        for reg, val in [
            (UC_X86_REG_EAX, arena),
            (UC_X86_REG_EBP, frame),
            (UC_X86_REG_EBX, 0),
            (UC_X86_REG_ESP, frame - 0x280),
        ]:
            u.reg_write(reg, val)
        u.emu_start(ea + 0xCE39, ea + 0x13680, count=200000)
        assert u.reg_read(UC_X86_REG_EIP) == ea + 0x13680
        count = (get(finalizers) - finalizers - 12) // 8
        assert [get(finalizers + 12 + 8 * i) for i in range(count)] == [ea + 0x11CB0, ea + 0x27050]
        row = [str(count), str(int(bool(get(ea + 0x59540)))), str(get(get(ea + 0x56964) + 4))]
        for i in range(0x84, 0xA0, 4):
            put(arena + 40000 + i, i)
        for index in range(32):
            binding = get(ea + 0x561B4 + 4 * index)
            if not binding:
                row.append('-')
            elif binding == ea + 0x25790:
                row.append(f'0:{index}:1')
            else:
                route_inputs.clear()
                call(binding, arena + 40000, index)
                assert len(route_inputs) == 1
                owner, local = route_inputs[0]
                row.append(f'{owner}:{local}:0')
        call(avs + 0x24610, finalizers)
        assert freed == ([arena + 24000] if allow_buffer else []) + [arena + 12288, arena + 4096]
        commands.append(f'R {notifiers} {int(allow_buffer)}')
        expected.append(' '.join(row))
    counts['route_cases'] = len(commands) - sum(counts.values())
    result = subprocess.check_output(
        [str(args.executable), '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=120
    ).splitlines()
    assert len(result) == len(expected), (len(result), len(expected))
    for i, (actual, original) in enumerate(zip(result, expected)):
        if actual != original:
            raise AssertionError((i, commands[i][:100], actual[:200], original[:200]))
    with args.report.open('x', encoding='utf8') as fp:
        json.dump(
            dict(
                status='passed',
                source_sha256=hashes,
                **counts,
                string_insertions=insertions,
                limits='Original event-bit, string, address, service-list, refresh and msgbuf instructions. Synthetic values only. Allocation, notification pool, mutex, event wait, task, alarm and logging boundaries; named-host cache always unavailable. Native side uses actual AVS pools, a worker and manually advanced alarm ticks. No live network.',
            ),
            fp,
            indent=2,
        )
    print('PASS AVS/EA3 service instruction comparisons', counts, 'string insertions', insertions)


if __name__ == '__main__':
    main()

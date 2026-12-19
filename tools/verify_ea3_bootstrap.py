"""Offline EA3/AVS startup comparisons. All test inputs are synthetic."""

import argparse
import hashlib
import itertools
import json
from pathlib import Path
import random
import struct
import subprocess
import sys


def map_pair(game_root):
    """Map both original images without Windows loading, initialization or host I/O."""
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    avs, ea = 0x10000000, 0x18000000
    hashes = {
        'libavs-win32.dll': 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91',
        'libavs-win32-ea3.dll': '12341ec08d67fc62adec8098dd3f439553f3eb9a1998a41c1fbeaf10d1ec82ae',
    }

    def put(p, v):
        u.mem_write(p, struct.pack('<I', v & 0xFFFFFFFF))

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def cstr(p):
        return bytes(u.mem_read(p, 512)).split(b'\0', 1)[0]

    exports = {}
    for base, (name, digest) in zip((avs, ea), hashes.items()):
        data = (game_root / 'modules' / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest
        pe = pefile.PE(data=data)
        old = pe.OPTIONAL_HEADER.ImageBase
        imports = [
            (sym.address - old, sym.ordinal)
            for lib in pe.DIRECTORY_ENTRY_IMPORT
            if lib.dll.lower() == b'libavs-win32.dll'
            for sym in lib.imports
        ]
        if base == avs:
            exports = {it.ordinal: base + it.address for it in pe.DIRECTORY_ENTRY_EXPORT.symbols}
        u.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage + 4095) & ~4095)
        u.mem_write(base, pe.get_memory_mapped_image(ImageBase=base))
        for rva, ordinal in imports:
            put(base + rva, exports[ordinal])
    arena, stack, end = 0x6000000, 0x7000000, 0x8000000
    for address in (arena, stack, end):
        u.mem_map(address, 65536)
    return u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / folder).resolve())
        for folder in ('data', 'modules', 'prop', 'dev')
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
    fields = []
    table = ea + 0x52CA0
    for i in range(44):
        kind, optional, offset, size, name, default = struct.unpack('<2BH3I', u.mem_read(table + 16 * i, 16))
        if kind == 255:
            break
        fields.append(
            (cstr(name).decode('ascii'), u.mem_read(avs + 0x67040 + kind, 1)[0], size, bool(optional))
        )
    assert len(fields) == 43 and kind == 255
    nodes, callbacks, allocated = {}, bytearray(), []
    environment, published, visited = {}, [], []
    private, released = [], []
    prefix_order = [ea + 0xAD20, ea + 0xB2A0, ea + 0xB880, ea + 0xBB40, avs + 0x12D70, ea + 0xCCD0]
    cleanups = [ea + 0xC230, ea + 0xC180]
    debug_node = arena + 7000
    temporary = arena + 8192
    local_time = 0
    stop_at = end
    mutex_calls = []
    high_sizes = []
    xrpc_order = [
        ea + i for i in (0x10FE0, 0xDA80, 0x29820, 0x299E0, 0x29C50, 0x29E60, 0x2A060, 0x2A150, 0x2A1D0)
    ]
    xrpc_cleanup = ea + 0x10F60

    def hook(uc, address, size, unused):
        # Re-entering a cached translation block with a different stop address
        # must never advance into the discovery worker, including on retries.
        if address == stop_at or address == ea + 0x120F0:
            uc.emu_stop()
            return
        sp = uc.reg_read(UC_X86_REG_ESP)
        value = 0
        if address in prefix_order or address in cleanups or address in xrpc_order or address == xrpc_cleanup:
            visited.append(address)
            return
        if address == 0x100194C0:
            assert get(sp + 4) == 0
            value = local_time & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, local_time >> 32)
        elif address == 0x10022AB0:
            mutex_calls.append('create')
            value = 0x60004
        elif address in (0x10022940, 0x100228B0, 0x10022A20):
            assert get(sp + 4) == 0x60004
            mutex_calls.append({0x10022940: 'lock', 0x100228B0: 'unlock', 0x10022A20: 'close'}[address])
        elif address == 0x1000BF70:  # name of the fixture root
            assert get(sp + 4) == 0x1234 and get(sp + 12) >= 4
            uc.mem_write(get(sp + 8), b'ea3\0')
            value = 4
        elif address == 0x100056F0:
            text = environment.get(cstr(get(sp + 4)))
            if text is not None:
                assert len(text) < get(sp + 12)
                uc.mem_write(get(sp + 8), text + b'\0')
                value = len(text) + 1
        elif address == 0x100056C0:
            key, text = cstr(get(sp + 4)), cstr(get(sp + 8))
            environment[key] = text
            published.append((key, text))
        elif address == 0x1000DB70:
            assert get(sp + 4) == debug_node
            for name in list(nodes):
                if name == 'debug' or name.startswith('debug/'):
                    del nodes[name]
        elif address == 0x1000C030:
            assert get(sp + 4) == debug_node and get(sp + 8) == 7
        elif address == 0x1000CC40:
            assert get(sp + 4) == 0 and get(sp + 8) == 0x1234
            value = nodes.get(cstr(get(sp + 12)).decode('ascii'), 0)
        elif address == 0x1002AE30:
            allocated.append(get(sp + 4))
            value = temporary
            uc.mem_write(value, bytes(get(sp + 4)))
        elif address == 0x1002AFD0:  # simulated high-end private allocations
            assert get(sp + 8) == 0 and 0 < get(sp + 4) <= 1024 and len(private) < 13
            high_sizes.append(get(sp + 4))
            value = arena + 32768 + 1024 * len(private)
            uc.mem_write(value, bytes(1024))
            private.append(value)
        elif address == 0x1002AF70:  # scratch vector, extended in place
            assert get(sp + 4) == temporary and get(sp + 8) < 4096
            value = temporary
        elif address == 0x1002ADF0:
            ptr = get(sp + 4)
            if ptr != temporary:
                assert ptr in private and ptr not in released
                released.append(ptr)
        elif address == end + 64:
            callbacks.append(get(sp + 4))
        elif address == 0x10011090:
            uc.mem_write(get(sp + 4), bytes([get(sp + 8) & 255]) * get(sp + 12))
        elif address == 0x1000A780:  # original fatal branch, never resume after it
            uc.emu_stop()
            return
        elif address not in (0x1000A920, 0x1000A950, 0x1000A980, 0x10006BD0):
            return
        uc.reg_write(UC_X86_REG_EAX, value)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    u.hook_add(UC_HOOK_CODE, hook)

    def call(address, *args, eax=0, edx=0, ecx=0, stop=end, sp=stack + 60000):
        nonlocal stop_at
        stop_at = stop
        u.mem_write(sp, struct.pack('<' + 'I' * (len(args) + 1), end, *args))
        for reg, value in (
            (UC_X86_REG_ESP, sp),
            (UC_X86_REG_EAX, eax),
            (UC_X86_REG_EDX, edx),
            (UC_X86_REG_ECX, ecx),
        ):
            u.reg_write(reg, value)
        try:
            u.emu_start(address, end, count=200000)
        except Exception as error:
            raise RuntimeError(f'Error at {u.reg_read(UC_X86_REG_EIP):08X} in {address:08X}') from error
        if stop != end and u.reg_read(UC_X86_REG_EIP) == 0x1000A780:
            return None
        assert u.reg_read(UC_X86_REG_EIP) == stop
        return u.reg_read(UC_X86_REG_EAX)

    commands, expected = [], []
    rng = random.Random(0xAD20)
    required = {name: (kind, b'X\0') for name, kind, _, optional in fields if not optional}
    cases = [required, {}]
    for name, kind, size, optional in fields:
        if not optional:
            cases.append({k: v for k, v in required.items() if k != name})
        values = [bytes(rng.randrange(1, 256) for _ in range(size)), bytes(size)]
        if kind == 11:
            values.extend([b'hello\0'[:size], b'a\0b', b''])
        for value in values:
            cases.append({**required, name: (kind, value)})
        cases.append({**required, name: (kind | 64, values[0])})
        cases.append({**required, name: (3 if kind != 3 else 5, b'\x01')})
        cases.append({**required, name: (kind, bytes(size + 1))})

    def install(case, parts):
        nodes.clear()
        for i, (name, (kind, payload)) in enumerate(case.items()):
            node = arena + 1024 + i * 64
            nodes[name] = node
            parts.extend([name, str(kind), payload.hex() or '-'])
            u.mem_write(node, bytes(48))
            u.mem_write(node + 44, len(payload).to_bytes(3, 'little') + bytes([kind]))
            native = payload if kind & 63 == 11 else payload[::-1]
            if 0 < len(native) <= 4:
                u.mem_write(node + 28, native)
            elif native:
                at = arena + 16384 + i * 256
                u.mem_write(at, native)
                put(node + 28, node - at)

    for case in cases:
        parts = ['M']
        install(case, parts)
        u.mem_write(arena, bytes(496))
        ok = call(0x10006C80, 0, 0x1234, arena, table) & 255
        commands.append(' '.join(parts))
        expected.append(bytes(u.mem_read(arena, 496)).hex() if ok else 'ERROR')
    counts = {'map_images': len(commands)}

    def validation(values):
        for i, field in enumerate(values):
            u.mem_write(arena + i * 256, field + b'\0')
        valid = (
            call(
                ea + 0xB4FC,
                0,
                0,
                0,
                arena + 3 * 256,
                arena + 4 * 256,
                eax=arena,
                edx=arena + 256,
                ecx=arena + 512,
            )
            == 0
        )
        valid = valid and call(ea + 0xB7C4, eax=arena + 5 * 256) == 0
        commands.append('V ' + ' '.join(v.hex() or '-' for v in values))
        expected.append('1' if valid else 'ERROR')

    good = [b'MBR', b'J', b'A', b'A', b'2019121100', b'0A']
    validation(good)
    for i, field in enumerate(good):
        for value in [b'', b'12345678', b'12345678X', b'1234567890X', b'123456789', b'12345678901']:
            row = good.copy()
            row[i] = value
            validation(row)
        for c in range(1, 256):
            row = good.copy()
            row[i] = field[:-1] + bytes([c])
            validation(row)
    counts['validation_cases'] = len(commands) - sum(counts.values())
    urls = [
        b'',
        b'/',
        b'host',
        b'http://host',
        b'http://host:0/',
        b'http://host:65535/',
        b'http://host:65536/',
        b'http://h:12345678/',
        b'http://host/a?b=c&d=e',
        b'https://fixture.invalid:1234/service/',
    ]
    for n in [0, 1, 14, 15, 16, 62, 63, 64, 174, 175, 176, 177, 255, 256]:
        urls.extend([b'x' * n + b'://a/', b'http://' + b'x' * n + b'/', b'http://host/' + b'x' * n])
    for c in range(1, 256):
        urls.extend(
            [
                b'h' + bytes([c]) + b'://a/',
                b'http://h' + bytes([c]) + b'a/',
                b'https://a/' + bytes([c]) + b'z',
            ]
        )
    for url in urls:
        u.mem_write(arena, url + b'\0')
        dst = arena + 4096
        u.mem_write(dst, bytes(512))
        ok = call(ea + 0x1E770, arena, dst) & 255
        commands.append('U ' + (url.hex() or '-'))
        expected.append(
            f'{cstr(dst).hex()} {cstr(dst+376).hex()} {get(dst+20)&65535} {cstr(dst+22).hex()}'
            if ok
            else 'ERROR'
        )
    counts['service_urls'] = len(commands) - sum(counts.values())
    for pad, cap, add, seal, fix in itertools.product(
        range(4), (0, 1, 2, 7, 32), (0, 1, 2, 5, 33), (0, 1), (0, 1)
    ):
        for space in [12 + 8 * cap, 15 + 8 * cap]:
            commands.append(f'F {pad} {space} {cap} {add} {seal} {fix}')
            callbacks.clear()
            allocated.clear()
            f = call(0x10024790, arena + pad, space, cap)
            if not f:
                expected.append('ERROR')
                continue
            for i in range(add):
                assert call(0x10024740, f, end + 64, 65 + i) == int(i < cap)
            if seal:
                call(0x10024720, f)
            if fix:
                fixed = call(0x10024690, f)
                if fixed:
                    assert get(f + 8) == 2
                    f = fixed
            active = (get(f) - f - 12) // 8
            status = get(f + 8)
            heap_bytes = sum((n + 63) & ~63 for n in allocated)
            call(0x10024610, f)
            call(0x10024610, f)
            expected.append(f'{active} {status} {heap_bytes} {callbacks.hex() or "-"}')
    counts['finalizer_cases'] = len(commands) - sum(counts.values())

    # Execute the same paired modules across the EA3 owner boundary. The
    # extended cases stop at service-list entry, before any discovery task.
    def text(value):
        return 11, value + b'\0'

    baseline = dict(
        zip(('soft/model', 'soft/dest', 'soft/spec', 'soft/rev', 'soft/ext', 'id/pcbid'), map(text, good))
    )
    baseline['id/hardid'] = text(b'fixture')
    keys = [
        b'/env/profile/' + key
        for key in (
            b'system_id',
            b'hardware_id',
            b'license_id',
            b'software_id',
            b'account_id',
            b'soft_id_code',
        )
    ]

    def prefix(product, account, case, *, now=None, interfaces=b''):
        nonlocal local_time, stop_at
        parts = ['P' if now is None else 'X', str(product), account.hex() or '-']
        if now is not None:
            assert len(interfaces) % 10 == 0 and len(interfaces) <= 40
            local_time = now
            parts.extend([str(now), interfaces.hex() or '-'])
            mutex_calls.clear()
            high_sizes.clear()
            # Populate the existing AVS interface cache using only synthetic
            # records. An unavailable adapter takes the original negative path.
            put(avs + 0x7C9A0, arena + 4096 if interfaces else 0)
            put(avs + 0x7CF78, len(interfaces) // 10)
            for i in range(len(interfaces) // 10):
                item = interfaces[i * 10 : (i + 1) * 10]
                record = avs + 0x7CF00 + i * 28
                u.mem_write(record + 2, item[4:])
                u.mem_write(record + 8, item[:4])
        install(case, parts)
        commands.append(' '.join(parts))
        if any(k.startswith('debug/') for k in case):
            nodes['debug'] = debug_node
        environment.clear()
        published.clear()
        visited.clear()
        private.clear()
        released.clear()
        environment[b'/env/avs2/product_mode'] = str(product).encode()
        environment[keys[-1]] = b'old'
        if account:
            environment[keys[-2]] = account
        u.mem_write(avs + 0x7B346, b'\x01')  # offline worker completed first scan
        status = call(ea + 0xAD20, 0x1234, stop=ea + 0x10FE0)
        f = get(ea + 0x56234)
        count = (get(f) - f - 12) // 8
        if status is None:
            assert visited in (prefix_order[:2], prefix_order)
            expected.append('ERROR')
        else:
            assert visited == prefix_order and count == 2 and get(f + 4) == 32
            assert [get(f + 12 + 8 * i) for i in range(2)] == cleanups[::-1]
            assert [name for name, _ in published] == keys
            sp = u.reg_read(UC_X86_REG_ESP)
            filters = [get(sp + 8 + i * 4) for i in range(3)]
            assert filters == [ea + 0x5625C, ea + 0x56264, ea + 0x5626C]
            flags = ''.join(str(int((get(sp + 20 + 4 * i) & 255) != 0)) for i in range(3))
            row = [
                bytes(u.mem_read(ea + 0x55F80, 496)).hex(),
                str(get(ea + 0x56258) & 255),
                str(get(ea + 0x5625A) & 255),
                str(count),
                cstr(get(sp + 4)).hex() or '-',
                flags,
                cstr(get(sp + 32)).hex() or '-',
            ]
            row.extend(value.hex() or '-' for _, value in published)
            for record in filters:
                vector = get(record)
                tokens = []
                while vector and get(vector):
                    assert len(tokens) < 256
                    tokens.append(cstr(get(vector)).hex())
                    vector += 4
                row.extend([str(len(tokens)), *tokens])
            if now is not None:
                allocated.clear()
                stop_at = ea + 0x120F0
                try:
                    u.emu_start(ea + 0x10FE0, end, count=300000)
                except Exception as error:
                    raise RuntimeError(
                        f'XRPC stopped at {u.reg_read(UC_X86_REG_EIP):08X}, trace={visited}'
                    ) from error
                assert u.reg_read(UC_X86_REG_EIP) == ea + 0x120F0
                assert visited == prefix_order + xrpc_order and allocated == [88]
                assert mutex_calls == ['create'] + ['lock', 'unlock'] * 8
                assert get(f) == f + 12 + 3 * 8 and get(f + 28) == xrpc_cleanup
                assert get(ea + 0x562C8) == ea + 0x56324 and get(ea + 0x56328) == ea + 0x56184
                assert get(ea + 0x56184) == 1 and get(ea + 0x5618C) == ea + 0x52F60
                assert high_sizes[-7:] == [31] * 6 + [43]
                sp = u.reg_read(UC_X86_REG_ESP)
                row.extend(
                    [
                        '3',
                        cstr(ea + 0x5631B).hex(),
                        cstr(ea + 0x562CC).hex() or '-',
                        ''.join(str(v) for v in u.mem_read(ea + 0x56318, 3)),
                        str(get(sp + 4)),
                        cstr(get(sp + 8)).hex(),
                        str(get(sp + 12)),
                        str(get(sp + 16) & 255),
                        str(sum((n + 63) & ~63 for n in high_sizes[-7:])),
                    ]
                )
                module = get(ea + 0x562C4)
                for block in private[-7:]:
                    assert module == block and get(module + 24) == module + 28
                    name = cstr(get(module))
                    assert name == cstr(get(module + 4)) and not get(module + 8)
                    row.extend([name.decode(), ''.join(str(v) for v in u.mem_read(module + 20, 2))])
                    method = get(module + 16)
                    j = 0
                    while get(method):
                        assert j < 63
                        row.extend(
                            [
                                cstr(get(method)).decode(),
                                str(get(method + 16)) + ''.join(str(v) for v in u.mem_read(method + 20, 4)),
                                ''.join(str(v) for v in u.mem_read(module + 28 + 3 * j, 3)),
                            ]
                        )
                        j += 1
                        method += 28
                    module = get(module + 12)
                assert not module
            expected.append(' '.join(row))
        # Keep the owner's stack-backed finalizer records alive below the
        # caller frame. Explicit cancellation is a native port control path.
        visited.clear()
        call(avs + 0x24610, f, sp=stack + 50000)
        if now is not None:
            assert visited == [xrpc_cleanup] + cleanups and mutex_calls[-1] == 'close'
            assert not get(ea + 0x562C0) and not get(ea + 0x562C4)
            assert released[:7] == private[-7:]
            del released[:7]
            del private[-7:]
        else:
            assert visited == cleanups[2 - count :]
        assert released == [p for pair in zip(private[1::2], private[::2]) for p in pair]

    for product, bits, service in itertools.product(
        (0, 1), range(8), [b'example.invalid', b'https://site.invalid:8443/a/b/', b'http://bad_host/']
    ):
        case = {
            **baseline,
            'network/services': text(service),
            'network/tag': text(b'fixture'),
            'id/softid': text(b'soft'),
            'option/pcbevent': (3, bytes([bits])),
            'debug/verbose': text(b'a.b|test:3,x_2'),
            'debug/text_xml': text(b'---'),
            'debug/plain': text(b''),
        }
        for bit, key in enumerate(('url_slash', 'ssl', 'http11')):
            case['network/' + key] = (52, bytes([(bits >> bit) & 1]))
        prefix(product, b'fixture', case)
    for product, account, configured in itertools.product(
        (0, 1), (b'', b'fixture'), (b'', b'fixture', b'different')
    ):
        prefix(product, account, {**baseline, 'id/accountid': text(configured)})
    for key in baseline:
        prefix(0, b'fixture', {k: v for k, v in baseline.items() if k != key})
    for i in range(32):
        prefix(
            0,
            b'fixture',
            {**baseline, 'debug/verbose': text(bytes(rng.randrange(1, 256) for _ in range(128)))},
        )
    counts['boot_prefix_cases'] = len(commands) - sum(counts.values())
    for product, n, service, tag in itertools.product(
        (0, 1),
        range(5),
        [b'site.invalid', b'https://site.invalid:8443/service/'],
        [b'', b'x', b'12345678', b'123456789012345'],
    ):
        case = {
            **baseline,
            'network/services': text(service),
            'network/tag': text(tag),
            'option/service': (3, bytes([n])),
            'servurl/nr_notifier': (3, bytes([n + 1])),
            'debug/verbose': text(b'message.get, sidmgr pcbtracker.Alive'),
            'debug/text_xml': text(b'pcbevent|sidmgr.open,other'),
            'debug/plain': text(b'facility.get'),
        }
        for bit, key in enumerate(('url_slash', 'ssl', 'http11')):
            case['network/' + key] = (52, bytes([rng.randrange(2)]))
        prefix(product, b'fixture', case, now=rng.getrandbits(64), interfaces=rng.randbytes(n * 10))
    counts['xrpc_registry_cases'] = len(commands) - sum(counts.values())
    actual = subprocess.check_output(
        [str(args.executable), '--batch'], input='\n'.join(commands) + '\n', text=True
    ).splitlines()
    assert len(actual) == len(commands), (len(actual), len(commands))
    for idx, (cmd, native, original) in enumerate(zip(commands, actual, expected)):
        if native != original:
            mismatch = next(
                (i for i, (a, b) in enumerate(zip(native, original)) if a != b),
                min(len(native), len(original)),
            )
            raise AssertionError(
                (
                    idx,
                    cmd[:100],
                    mismatch,
                    native[mismatch : mismatch + 50],
                    original[mismatch : mismatch + 50],
                )
            )
    args.report.write_text(
        json.dumps(
            {
                'status': 'passed',
                'source_sha256': hashes,
                **counts,
                'limits': 'Original EA3 boot through XRPC or service-list call entry or fatal branch. Synthetic nodes, name/search/removal, '
                'environment, clock, adapter cache, mutex, log and allocator fixtures. No network or cabinet data.',
            },
            indent=2,
        )
        + '\n',
        encoding='utf8',
    )
    print('PASS EA3/AVS instruction comparisons:', counts)


if __name__ == '__main__':
    main()

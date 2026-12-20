"""Offline EA3 cache initialization and file checks against the selected original DLLs."""

import argparse
import hashlib
import itertools
import json
from pathlib import Path
import random
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair
from verify_original_launcher import events


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / name).resolve())
        for name in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_ESP,
        UC_X86_REG_EIP,
        UC_X86_REG_EDX,
        UC_X86_REG_ECX,
    )

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    base = 0x9000000
    u.mem_map(base, 0x600000)
    path = arena + 64
    u.mem_write(path, b'/prop/share-config.xml\0')
    # Only the bounded reader and platform operations are provided by the
    # fixture. Execute the original property query, parser, psmap, digest,
    # configuration, clock math, alarm callback and finalizer dispatcher.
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
            39,
            40,
            41,
            47,
            58,
            61,
            65,
            67,
            72,
            75,
            76,
            78,
            79,
            161,
            163,
            207,
            232,
            276,
            277,
            280,
            281,
            288,
            355,
            356,
            357,
            358,
            359,
        )
    }
    ops.update(
        {
            avs + 0x2AE34: 'private',
            avs + 0x2ADF4: 'release',
            ea + 0xC330: 'product',
            ea + 0x112F0: 'line',
            ea + 0x35A30: 'listener',
            ea + 0x34EF0: 'circle',
            end + 64: 'read',
        }
    )
    parts = (0x28CF0, 0x29720, 0x2FDC0, 0x34270, 0x20310, 0x30A30, 0x35BC0)
    callbacks = (0x29450, 0x2FC50, 0x16640, 0x202F0, 0x30830, 0x35A00)
    ops.update({ea + k: 'visit' for k in parts + callbacks})
    expected = []
    commands = []
    allocs = {}
    order = []
    sizes = []
    pools = []
    io = []
    worker = []
    raw = None
    mode = 'config'
    pos = 0
    stop = None
    soft = b'MBR:J:A:A:2019121100'
    timer = 0
    system = b'fixture'
    product = 0
    line = -1
    mono = 8000
    wall = 2000003
    loaded = False
    workspace = 0
    next_block = 0

    def reset():
        nonlocal next_block, pos, stop, loaded, workspace, timer
        next_block = base + 0x100000
        pos = workspace = timer = 0
        stop = None
        loaded = False
        for group in (order, sizes, pools, io, allocs, worker):
            group.clear()

    def hook(uc, address, size, unused):
        nonlocal next_block, pos, stop, loaded, workspace, timer
        op = ops[address]
        sp = uc.reg_read(UC_X86_REG_ESP)

        def arg(i):
            return get(sp + 4 * i)

        value = 0
        if op == 161:
            if arg(4) == ea + 0x53D00:
                loaded = bool(arg(2))
            return
        if op == 'visit':
            order.append(address - ea)
            return
        if op in ('listener', 'circle', 355, 359):
            stop = op
            uc.emu_stop()
            return
        if op == 'product':
            value = product
        elif op == 'line':
            assert arg(1) == 5 and cstr(arg(2)) == b'line/class' and arg(4) == 1
            if line < 0:
                value = -1
            else:
                uc.mem_write(arg(3), bytes([line]))
                value = 1
        elif op == 207:
            tag = {b'/env/profile/soft_id_code': soft, b'/env/profile/system_id': system}[cstr(arg(1))]
            value = len(tag) + 1
            assert value <= arg(3)
            uc.mem_write(arg(2), tag + b'\0')
        elif op == 232:
            assert arg(3) < 0x400000
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op in ('private', 288):
            n = arg(1) if op == 288 else uc.reg_read(UC_X86_REG_EAX)
            assert 0 < n <= 0x100000
            value = next_block
            next_block += (n + 63) & ~63
            assert next_block < base + 0x600000
            uc.mem_write(value, bytes(n))
            allocs[value] = n
            if op == 288:
                assert arg(2) == 0
                sizes.append(n)
            elif mode == 'config':
                workspace = n
        elif op == 'release':
            allocs.pop(uc.reg_read(UC_X86_REG_EAX))
        elif op == 58:
            if mode == 'config':
                assert arg(1) == path
            assert arg(2) == 1 and arg(3) == 420
            pos = 0
            value = 0x180004 if raw is not None else -1
        elif op in (61, 'read'):
            assert op == 'read' or arg(1) == 0x180004
            data = raw[pos : pos + arg(3)]
            value = len(data)
            pos += value
            if value:
                uc.mem_write(arg(2), data)
        elif op in (78, 79):
            assert mode == 'file'
            uc.mem_write(arg(2), bytes(40))
            put(arg(2) + 28, len(raw))
            put(arg(2) + 36, 2)
            value = 1
        elif op == 15:
            value = 0x60004
        elif op == 24:
            value = 0xC0004
        elif op == 39:
            assert arg(1) == ea + 0x2FE80
            timer = arg(1)
            value = 0x100004
        elif op == 41:
            assert arg(1) == 0x100004 and arg(2) == 100 and arg(3) == 0
        elif op == 47:
            ms = {2: mono, 3: wall}[arg(1)]
            value = ms & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, ms >> 32)
        elif op in (67, 72, 75, 76):
            if op == 75:
                assert arg(2) == 493
            io.append(op)
            value = -1
        elif op == 276:
            assert not arg(1) % 16 and arg(4) == 16 and arg(1) - 16 in allocs
            pools.append((arg(2), arg(3)))
            value = 0x20000 + len(pools)
        elif op == 280:
            assert arg(2) == 9
            put(arg(3), 0)
        elif op == 6:
            assert arg(1) == ea + 0x302F0 and arg(3) == 4096 and arg(4) == 2
            value = 0x40004
        elif op == 27:
            assert [arg(i) for i in (1, 2, 3, 5, 6)] == [0xC0004, 3, 1, 5000, 0]
            assert len(worker) < 3
            bits = (0, 2, 1)[len(worker)]
            put(arg(4), bits)
            worker.append(bits)
        elif op == 26:
            assert arg(1) == 0xC0004 and arg(2) == 1
        elif op == 163:
            # Diagnostic dumps are suppressed. The real map import still ran.
            pass
        uc.reg_write(UC_X86_REG_EAX, value & 0xFFFFFFFF)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    for a in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=a, end=a)

    def call(func, *params, eax=0, edx=0, ecx=0, top=45000):
        nonlocal stop
        sp = stack + top
        stop = None
        u.mem_write(sp, struct.pack('<' + 'I' * (1 + len(params)), end, *params))
        for reg, val in (
            (UC_X86_REG_EAX, eax),
            (UC_X86_REG_ECX, ecx),
            (UC_X86_REG_EDX, edx),
            (UC_X86_REG_ESP, sp),
        ):
            u.reg_write(reg, val)
        try:
            u.emu_start(func, end, count=4000000)
        except Exception as err:
            raise RuntimeError(
                f'Unexpected call from {func:08X} at {u.reg_read(UC_X86_REG_EIP):08X} on case {len(expected)}'
            ) from err
        pc = u.reg_read(UC_X86_REG_EIP)
        assert pc == end or stop is not None, (hex(pc), len(expected))
        return u.reg_read(UC_X86_REG_EAX)

    def xml(text):
        return ('<?xml version="1.0" encoding="Shift-JIS"?>' + text).encode()

    def wire(doc):
        stream = events(doc)
        encoding = next(stream).split()[1]
        return encoding + '\n' + '\n'.join(stream) + '\n'

    def cfg(doc, debug=None, prod=0, cls=-1, clock=8000, wall_ms=2000003):
        nonlocal raw, product, line, mono, wall, system
        reset()
        product, line, mono, wall = prod, cls, clock, wall_ms
        system = f'fixture{len(commands)}'.encode('ascii')
        debug_node = 0
        if debug:
            raw = debug
            prop = call(avs + 0xB080, 23, base, 0x100000)
            assert prop and call(avs + 0xB180, prop, 0, end + 64, 0) < 0x80000000
            u.mem_write(arena + 500, b'/fscache\0')
            debug_node = call(avs + 0xCC40, prop, 0, arena + 500)
            assert debug_node
        raw = doc
        commands.append(
            f'C {product} {line} {mono//1000+131070} {wall} {system.decode()} {int(doc is not None)} {int(bool(debug))}\n'
            + (wire(doc) if doc else '')
            + (wire(debug) if debug else '')
        )
        call(ea + 0x28B40, 0, path, debug_node, top=61000)
        if stop in (355, 359):
            expected.append('rejected')
            return
        assert stop in ('listener', 'circle') and order == list(parts), (stop, order)
        image = bytes(u.mem_read(ea + 0x59680, 216))
        assert (stop == 'listener') == bool(image[202])
        entries, slots = struct.unpack_from('<2H', image, 8)
        assert sizes == [entries * 80 + 67, slots * 48 + 67] and pools == [(72, entries), (28, slots)]
        assert io == ([75, 72] if image[84] else [76, 75, 75, 72])
        assert (
            get(ea + 0x5976C) == mono // 1000 + 131070
            and get(ea + 0x59770) == (wall // 1000 - get(ea + 0x5976C)) & 0xFFFFFFFF
        )
        assert len(allocs) == 2 and timer
        coeff = get(ea + 0x5978A) & 65535
        last = get(ea + 0x59784)
        expected.append(f'{image.hex()} {coeff} {last} {workspace} {int(loaded)}')
        assert call(timer, 0, 81000, 0) == 1 and get(ea + 0x5976C) == 131151
        call(ea + 0x302F0, 0)
        assert worker == [0, 2, 1]
        call(ea + 0x28B10)
        assert order[7:] == list(reversed(callbacks)) and not allocs
        assert io == ([75, 72] if image[84] else [76, 75, 75, 72, 76, 75])

    def wrapped(body):
        return xml('<share><a/><b/><c/><d/>' + body + '</share>')

    cfg(None)
    cfg(xml('<share/>'))
    cfg(wrapped(''))
    cfg(
        wrapped('<nr_files __type="u16">4</nr_files>'),
        xml('<fscache><enable_server __type="bool">0</enable_server></fscache>'),
    )
    cabinet = args.game_root / 'prop/share-config.xml'
    if cabinet.is_symlink() or not cabinet.resolve().is_relative_to(args.game_root.resolve()):
        raise ValueError('Cache config outside selected root')
    cfg(cabinet.read_bytes())
    assert loaded and workspace == 1128 and pools == [(72, 10), (28, 4)]
    assert get(ea + 0x59680) == 2147483648 and get(ea + 0x59684) == 0
    cfg(xml('<wrong><a/><b/><c/><d/></wrong>'))

    def element(tag, kind, value):
        head, sep, tail = tag.partition('/')
        if sep:
            return f'<{head}>' + element(tail, kind, value) + f'</{head}>'
        return f'<{tag} __type="{kind}">{value}</{tag}>'

    def part(body):
        return '<part><MBRJAA>' + body + '</MBRJAA></part>'

    # Derive each field and its type from the selected map, not a copy of the C++ defaults.
    cases = []
    for i in range(27):
        kind, optional, offset, size, name, default = struct.unpack(
            '<2BH3I', u.mem_read(ea + 0x53D00 + i * 16, 16)
        )
        tag = cstr(name).decode()
        assert optional == 1
        typename, val = {
            9: ('u64', 9876543210),
            5: ('u16', 33),
            10: ('str', '/tmp/dir'),
            50: ('bool', int(default == 0)),
            7: ('u32', 50000123),
            3: ('u8', 9),
        }[kind]
        good = element(tag, typename, val)
        bad = element(tag, 'u8' if kind != 3 else 'u16', 1)
        cases.extend([good, bad, part(good), part(bad)])
    for body in cases:
        cfg(wrapped(body))
    for prod, cls, verbose in itertools.product((0, 1), (-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 255), (0, 1)):
        cfg(
            wrapped(
                element('verbose', 'bool', verbose)
                + element('log_mask', 'u16', 0x17F)
                + '<server><max_bps_server __type="u32">10000001</max_bps_server>'
                '<max_bps_direct __type="u32">9876543</max_bps_direct></server>'
            ),
            None,
            prod,
            cls,
        )
    for prod, debug in itertools.product(
        (0, 1),
        (
            '',
            element('enable_server', 'bool', 0),
            element('proxy_port', 'u16', 6500) + element('port', 'u16', 138),
            element('port', 'u16', 99) + element('enable_server', 'u8', 0),
            element('port', 'u32', 2),
        ),
    ):
        cfg(wrapped(element('circle/port', 'u16', 1043)), xml('<fscache>' + debug + '</fscache>'), prod)
    for n in (1, 2, 3, 4, 5, 9, 10, 15, 16, 17, 24, 27):
        cfg(wrapped(element('pool_dir', 'str', 'x' * n) + part(element('pool_dir', 'str', '/q'))))
    rand = random.Random(2019121100)
    for period, fluctuate, fast in itertools.product(
        (1, 2, 3, 4, 50, 600, 10799, 10800, 10801, 65000, 150000, 0xFFFFFFFF), (0, 1), (0, 1)
    ):
        cfg(
            wrapped(
                element('server/retry_time_direct', 'u32', period)
                + element('fluctuate_period', 'bool', fluctuate)
                + element('fast_start', 'bool', fast)
            ),
            clock=rand.randrange(1 << 32),
            wall_ms=rand.randrange(1 << 55),
        )
    counts = {
        'startup_cases': len(commands),
        'mounted_configurations': 1,
        'rejections': expected.count('rejected'),
    }
    counts['idle_worker_cases'] = len(commands) - counts['rejections']
    # Synthetic buffers only. Neither the original reader nor the paired native
    # process gets a writable handle to the selected cache.
    mode = 'file'

    def crc(data):
        u.mem_write(arena + 1200, data)
        return call(exports[260], 0, arena + 1200, len(data)) & 65535

    def sample(payload, goal=None, digest=None):
        if goal is None:
            goal = len(payload)
        if digest is None:
            digest = hashlib.md5(payload, usedforsecurity=False).digest()
        prefix = struct.pack('>I', 0x8ADF327A)
        tail = struct.pack('>II', goal, 0x12345678) + bytes(16) + digest
        check = crc(prefix + tail)
        return prefix + struct.pack('>HH', check, check ^ 0xFFFF) + tail + payload

    def file(data, full):
        nonlocal raw
        reset()
        raw = data
        status = call(ea + 0x346D0, eax=path, edx=arena + 700, ecx=1 - full)
        assert not stop and not allocs
        actual = 0 if status >= 0x80000000 else status
        checked = u.mem_read(arena + 713, 1)[0] if actual else 0
        partial = int(bool(actual and actual < get(arena + 704)))
        expected.append(f'{int(actual>0)} {actual} {checked} {partial} {int(not actual)}')
        commands.append(f'F {full} ' + (data.hex() or '-') + '\n')

    for n in (0, 1, 2, 3, 15, 55, 56, 63, 64, 65, 511, 512, 513, 16383, 16384, 16385, 33013):
        block = rand.randbytes(n)
        for data in (sample(block), sample(block, goal=n + 5), sample(block, digest=bytes(16))):
            for full in (0, 1):
                file(data, full)
    valid = sample(b'cache file')
    for data in (
        b'',
        valid[:1],
        valid[:45],
        valid[:48],
        valid + b'x',
        sample(b'abc', goal=0x7FFFFFFF, digest=bytes(16)),
        sample(b'abc', goal=0xFFFFFFFF),
    ):
        for full in (0, 1):
            file(data, full)
    for i in range(48):
        damaged = bytearray(valid)
        damaged[i] ^= 1
        file(bytes(damaged), 1)
    counts['file_cases'] = len(commands) - counts['startup_cases']
    counts['accepted_files'] = sum(row.startswith('1 ') for row in expected[counts['startup_cases'] :])
    counts['rejected_files'] = counts['file_cases'] - counts['accepted_files']
    result = subprocess.run(
        [str(args.executable), '--batch'], input=''.join(commands), text=True, capture_output=True, timeout=90
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:160])
    answers = result.stdout.splitlines()
    assert len(answers) == len(expected)
    for i, (left, right) in enumerate(zip(expected, answers)):
        if left != right:
            raise AssertionError(f'Native cache comparison mismatch at case {i}')
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Memory-backed original I/O, synthetic environment, facility and descriptor fixtures. '
        'The paired configuration and timing comparison stops before listener or discovery. '
        'Original callback and idle task run with synthetic waits. File checks use temporary native files only. '
        'No production cache update, socket, download, live service or device validation.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS EA3 share', counts)


if __name__ == '__main__':
    main()

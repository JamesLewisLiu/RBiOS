"""Compare original EA3 eacoin setup, typed cabinet rules, slots, idle waits and shutdown."""

import argparse
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair
from verify_original_launcher import events as xml_events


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
        raise ValueError('Use a new report outside original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, hashes, exports, arena, stack, end, put, get, cstr = map_pair(args.game_root)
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
            164,
            232,
            288,
            289,
            290,
            291,
            355,
            356,
            357,
            358,
            359,
        )
    }
    base = 0x9000000
    u.mem_map(base, 0x400000)
    reader = end + 64
    ops[reader] = 'read'
    ops[ea + 0xC520] = 'service'
    ops[ea + 0xDA10] = 'unexpected'
    ops[ea + 0x22BD0] = 'event'
    allocs = {}
    next_block = base + 0x200000
    requests = []
    rules = []
    fatal = False
    reached = False
    raw = b''
    pos = 0
    opt = 0

    def hook(uc, address, size, unused):
        nonlocal next_block, pos, fatal, reached
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[address]
        value = 0

        def arg(n):
            return get(sp + n * 4)

        if op == 'read':
            chunk = raw[pos : pos + arg(3)]
            pos += len(chunk)
            value = len(chunk)
            if chunk:
                uc.mem_write(arg(2), chunk)
        elif op == 'service':
            assert cstr(arg(1)) == b'eacoin' and arg(2) == 0
            value = int(available)
        elif op == 'unexpected':
            raise RuntimeError('unexpected request')
        elif op == 'event':
            record = arg(2)
            rules.append(f"{cstr(record).hex() or '-'}:{get(record+178)&255}:{get(record+180)&65535}")
            return
        elif op == 24:
            value = 0xC0004
        elif op == 6:
            assert [arg(i) for i in (1, 2, 3, 4)] == [ea + 0x6250, ea + 0x55F00, 4096, 2]
            reached = True
            value = 0x40004
        elif op == 27:
            assert [arg(i) for i in range(1, 7)] == [
                0xC0004,
                0x80000000 if available else 0x7FFFFFFF,
                1,
                0,
                0 if available else 100,
                0,
            ]
            waits.append(arg(2))
            uc.mem_write(ea + 0x55F74, bytes(1))
        elif op in (8, 13, 16, 25, 26):
            shutdown.append(op)
        elif op == 164:
            assert cstr(arg(1)) == b'/dev/nvram/eacoin.xml' and arg(2) == 7 and arg(4) == capacity
            value = opt
        elif op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op in (288, 289, 290):
            if op == 288:
                assert arg(2) == 0
            n = arg(2) if op == 290 else arg(1)
            requests.append(n)
            assert 0 < n < 0x100000
            value = next_block
            next_block += (n + 63) & ~63
            assert next_block < base + 0x400000
            uc.mem_write(value, bytes(n))
            allocs[value] = n
            if op == 290:
                uc.mem_write(value, bytes(uc.mem_read(arg(1), allocs.pop(arg(1)))))
        elif op == 291:
            allocs.pop(arg(1))
        elif op == 15:
            value = 0x60004
        elif op in (355, 359):
            fatal = True
            uc.emu_stop()
            return
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, value)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(addr, *params):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(params) + 1), end, *params))
        u.reg_write(UC_X86_REG_ESP, sp)
        try:
            u.emu_start(addr, end, count=30000000)
        except Exception as err:
            raise RuntimeError(
                f'Unexpected call at {u.reg_read(UC_X86_REG_EIP):08X} from {addr:08X}'
            ) from err
        if not fatal:
            assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    def parse(doc, addr, size, flags):
        nonlocal raw, pos
        raw = doc
        pos = 0
        prop = call(avs + 0xB080, flags, addr, size)
        if flags == 7 and not prop:
            return 0
        assert prop
        status = call(avs + 0xB180, prop, 0, reader, 0)
        if flags == 7 and status & 0x80000000:
            return 0
        assert not status & 0x80000000, hex(status)
        return prop

    def find(prop, path):
        u.mem_write(arena, path.encode() + b'\0')
        return call(avs + 0xCC40, prop, 0, arena)

    def stats(node):
        size = call(avs + 0xB840, 0, node, arena + 100)
        return [size, *struct.unpack('<5I', u.mem_read(arena + 100, 20))]

    def tokens(doc):
        events = xml_events(doc)
        # Only typed event fixtures go to the native process, not an additional
        # hex dump of the cabinet. Values never enter the JSON report or argv.
        encoding = next(events).split()[1]
        return encoding + '\n' + '\n'.join(events)

    def xml(body):
        return ('<?xml version="1.0" encoding="Shift-JIS"?>' + body).encode()

    commands = []
    expected = []
    shutdown = []
    waits = []
    capacity = 32768
    available = False

    def check(config, options, pcb=True, work=32768):
        nonlocal reached, fatal, next_block, capacity, opt, available
        shutdown.clear()
        waits.clear()
        rules.clear()
        requests.clear()
        allocs.clear()
        capacity = work
        next_block = base + 0x200000
        reached = fatal = False
        # Each case starts with its own registry, empty event table and tracker.
        u.mem_write(ea + 0x55F00, bytes(128))
        u.mem_write(arena, bytes(8192))
        prop = parse(config, base, 0x100000, 23)
        arg = find(prop, '/ea3')
        assert arg
        coin = find(prop, '/ea3/pos/eacoin')
        size = stats(coin)[0] if coin else 0
        opt = parse(options, base + 0x100000, capacity, 7) if options and capacity >= 848 else 0
        client = arena + 2048
        events = arena + 3072
        tracker = arena + 5000
        put(client + 136, tracker)
        if pcb:
            put(client + 140, events)
        put(events + 304, 32)
        put(events + 300, arena + 4096)
        allocs[arena + 4096] = 128
        put(ea + 0x562C0, 0x60004)
        put(ea + 0x562C4, 0)
        for i in range(3):
            put(ea + 0x5630C + i * 4, ea + 0x5625C + 8 * i)
            put(ea + 0x5625C + 8 * i, 0)
        command = f'{int(pcb)} {int(options is not None)}\n' + tokens(config) + '\n'
        if options is not None:
            command += tokens(options) + '\n'
        commands.append(command)
        call(ea + 0x6930, client, arg)
        if fatal:
            expected.append('rejected')
            return
        image = bytes(u.mem_read(ea + 0x55F04, 80))
        assert reached == bool(image[0])
        count = get(ea + 0x55F48) + 1 if reached else 0
        if reached:
            table = get(ea + 0x55F64)
            for i in range(count):
                slot = get(table + 4 * i)
                assert get(slot) == i and not get(slot + 4) and not get(slot + 28)
                assert bytes(u.mem_read(slot + 8, 20)) == b'\xff' * 20 and get(slot + 300) == 0xFFFFFFFF
            module = get(ea + 0x562C4)
            assert cstr(get(module)) == b'eacoin' and not any(u.mem_read(module + 20, 2))
            methods = get(module + 16)
            assert [cstr(get(methods + 28 * i)) for i in range(10)] == [
                b'checkin',
                b'checkout',
                b'consume',
                b'getbalance',
                b'getecstatus',
                b'touch',
                b'opchpass',
                b'opcheckin',
                b'opcheckout',
                b'getlog',
            ]
            for i in range(10):
                assert get(methods + 28 * i + 16) == 0 and get(methods + 28 * i + 20) == 0x10001
            assert not get(methods + 280)
        else:
            assert not get(ea + 0x562C4)
        row = [
            image.hex(),
            size if reached else 0,
            count,
            int(bool(get(ea + 0x55F5C))),
            get(tracker + 316),
            get(events + 308),
            len(rules),
            *rules,
            '|',
            *requests,
        ]
        expected.append(' '.join(map(str, row)))
        if reached:
            # Let the worker see both service table outcomes in isolation. No
            # active slot is present; attempting any XRPC call is an error.
            for available in (False, True):
                u.mem_write(ea + 0x55F74, b'\1')
                call(ea + 0x6250, ea + 0x55F00)
                assert not u.mem_read(ea + 0x55F7C, 1)[0]
        call(ea + 0x6840)
        assert shutdown == ([26, 13, 8, 25, 16] if reached else [])
        assert waits == ([0x7FFFFFFF, 0x80000000] if reached else [])

    def config(body, enable=1, slots=2, work=32768, control='/opt/control'):
        return xml(
            f'<ea3><eacoin><enable __type="u8">{enable}</enable><nr_vslot __type="u32">{slots}</nr_vslot>'
            f'<sz_opt_buf __type="u32">{work}</sz_opt_buf><control_ref>{control}</control_ref></eacoin>'
            f'<pos><eacoin>{body}</eacoin></pos></ea3>'
        )

    def options(player=1, price=100, control=1):
        return xml(
            f'<opt><control __type="u8">{control}</control><player __type="u8">{player}</player>'
            f'<price __type="u16">{price}</price></opt>'
        )

    def rule(name):
        return (
            '<type>consume</type>'
            + (f'<event>{name}</event>' if name else '')
            + '<player_ref>/opt/player</player_ref><price_ref>/opt/price</price_ref>'
        )

    first = '<game><start>' + rule('test.start') + '</start></game>'
    check(xml('<ea3/>'), None)
    check(xml('<ea3><eacoin><enable __type="u8">1</enable></eacoin></ea3>'), options())
    for pcb, enable, player, slots in itertools.product((False, True), (0, 1, 7), (0, 1, 2, 3), (0, 1, 2, 4)):
        check(config(first, enable, slots), options(player), pcb)
    for price, ctl, ref in itertools.product(
        (0, 1, 255, 256, 65535), (0, 1, 255), ('/opt/control', '/opt/missing')
    ):
        check(config(first, control=ref), options(price=price, control=ctl))
    for work in (16, 800, 847, 848, 1000, 1024, 32768):
        check(config(first, work=work), options(), work=work)
    for length in (0, 1, 2, 48, 49, 50, 51, 64):
        check(config('<a>' + rule('x' * length) + '</a>'), options())
    for n in (1, 2, 5, 16, 31, 32, 33, 40):
        for unique in (False, True):
            check(
                config(
                    ''.join(
                        f'<key{i}>' + rule(f'fixture{i if unique else 1}') + f'</key{i}>' for i in range(n)
                    )
                ),
                options(),
            )
    for bad in (
        first.replace('consume', 'invalid'),
        first.replace('/opt/price', '/opt/x'),
        first.replace('player_ref', 'missing'),
        first.replace('price_ref', 'missing'),
        first.replace('<event>test.start', '<event __type="u8">1'),
        '<' + 'x' * 32 + '><' + 'y' * 28 + '>' + first + '</' + 'y' * 28 + '></' + 'x' * 32 + '>',
    ):
        check(config(bad), options())
    for doc in (
        None,
        options().replace(b'player __type="u8"', b'player __type="u16"'),
        options().replace(b'price __type="u16"', b'price __type="u8"'),
        options().replace(b'control __type="u8"', b'control __type="u16"'),
    ):
        check(config(first), doc)
    for old, new in (
        (b'enable __type="u8"', b'enable __type="u16"'),
        (b'nr_vslot __type="u32"', b'nr_vslot __type="u16"'),
    ):
        check(config(first).replace(old, new), options())
    counts = {'synthetic_cases': len(commands), 'rejected': expected.count('rejected')}

    def mounted(rel):
        src = args.game_root / rel
        if src.is_symlink() or not src.resolve().is_relative_to(args.game_root.resolve()):
            raise ValueError('Mounted input outside selected directory')
        return src.read_bytes()

    check(mounted('prop/ea3-config.xml'), mounted('dev/nvram/eacoin.xml'))
    assert reached and not fatal and len(rules) == 2
    counts.update(
        mounted_cases=1,
        worker_waits=2 * sum(row != 'rejected' and not row.startswith('00') for row in expected),
    )
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input=''.join(commands),
        text=True,
        capture_output=True,
        timeout=120,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:150])
    actual = result.stdout.splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (left, right) in enumerate(zip(expected, actual)):
        if left != right:
            at = next((j for j, (a, b) in enumerate(zip(left, right)) if a != b), min(len(left), len(right)))
            raise AssertionError(f'Eacoin case {i} differs at output column {at} ({len(left)}, {len(right)})')
    # The TEST caller uses exports 98 and 99, not login or service readiness.
    # The actual guard, idle and in-flight branches, plus the independent
    # /eacoin/reset operation, run against synthetic slot images only.
    controls = []
    reference = []
    work = base + 0x300000
    table = work + 256
    u.mem_write(work, b'/eacoin/reset\0')
    put(ea + 0x55F64, table)
    put(ea + 0x55F68, 0x60004)

    def signed(v):
        return struct.unpack('<i', struct.pack('<I', v))[0]

    for flags, prior, busy, n in itertools.product(range(16), range(2), range(2), (1, 2, 3, 8)):
        seed = len(controls)
        controls.append(f'{flags} {prior} {busy} {n} {seed}')
        slots = work + 512 + 4 * (seed % 4)
        for i in range(n):
            put(table + 4 * i, slots + i * 556)
        u.mem_write(slots, bytes((37 * j + seed) & 255 for j in range(n * 556)))
        put(ea + 0x56190, flags & 1)
        put(ea + 0x56298, (flags >> 3) & 1)
        put(ea + 0x55F48, n - 1)
        u.mem_write(ea + 0x55F04, bytes([(flags >> 1) & 1]))
        u.mem_write(ea + 0x55F7C, bytes([(flags >> 2) & 1, prior]))
        put(ea + 0x55F78, slots if busy else 0)

        def pending():
            return u.mem_read(ea + 0x55F7D, 1)[0]

        def records():
            return bytes(u.mem_read(slots, n * 556)).hex()

        begin = signed(call(ea + 0x7340))
        row = [begin, pending()]
        assert begin == (0 if flags == 7 else -15)
        row.extend([call(ea + 0x7280), pending(), records()])
        put(ea + 0x55F78, 0)
        row.extend([call(ea + 0x7280), pending(), records()])
        row.extend([signed(call(ea + 0x83B0, work)), records()])
        assert not fatal
        reference.append(' '.join(map(str, row)))
    observed = subprocess.check_output(
        [str(args.executable), '--test-control'], input='\n'.join(controls) + '\n', text=True, timeout=30
    ).splitlines()
    for i, (a, b) in enumerate(zip(reference, observed, strict=True)):
        if a != b:
            field = next(j for j, (x, y) in enumerate(zip(a.split(), b.split(), strict=True)) if x != y)
            raise AssertionError(f'TEST abort sample {i}, field {field} differs')
    counts.update(test_abort_cases=len(controls), test_slot_images=3 * sum((1, 2, 3, 8)) * 16 * 2 * 2)
    report = dict(
        status='passed',
        dll_sha256=hashes,
        **counts,
        limits='Original AVS property operations, EA3 registration, rules, slots, idle worker, TEST abort and local reset. Memory, service, tasks, waits, locks and logs are fixtures. Busy command cases have a non-null marker only. No live calls or payments.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS original EA3 eacoin comparisons', counts)


if __name__ == '__main__':
    main()

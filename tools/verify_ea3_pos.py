"""Check packed AVS subtree sizing and the original read-only EA3 POS setup path."""

import argparse
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET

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
    ops = {exports[k]: k for k in (15, 16, 17, 18, 164, 232, 288, 290, 291, 355, 356, 357, 358, 359)}
    base = 0x9000000
    u.mem_map(base, 0x400000)
    reader = end + 64
    ops[reader] = 'read'
    ops[ea + 0x199C0] = 'book'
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

    def label(p):
        return cstr(p).hex() or '-'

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
        elif op == 'book':
            reached = True
            uc.emu_stop()
            return
        elif op == 'event':
            caller = get(sp) - ea
            record = arg(2)
            if caller == 0x23C7B:
                rules.append(f'0:{label(record)}:{get(record+178)&255}:{get(record+179)&255}')
            else:
                assert caller in (0x23D53, 0x23DEC)
                source = get(record + 50) & 255
                count = get(record + 51) & 255
                assert source in (1, 2) and count <= 4
                rules.append(
                    f'{source}:{label(record)}:0:0'
                    + ''.join(f':{get(record+182+i*134)&255}' for i in range(count))
                )
            return
        elif op == 164:
            assert cstr(arg(1)) == b'/dev/nvram/coin.xml' and arg(2) == 7 and arg(4) == capacity
            value = opt
        elif op == 232:
            uc.mem_write(arg(1), bytes([arg(2) & 255]) * arg(3))
            value = arg(1)
        elif op in (288, 290):
            if op == 288:
                assert arg(2) == 0
            n = arg(1) if op == 288 else arg(2)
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
        if not (fatal or reached):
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

    commands, expected = [], []
    samples = ['<coin/>', '<coin attr="value"/>', '<coin><a/><b/><a/></coin>']
    for tag, n in itertools.product(
        ('a', 'abcd', 'abcdefghi', 'longer_name_1234'), (1, 3, 4, 5, 7, 8, 11, 12, 13, 19, 32, 47)
    ):
        samples.append(f'<coin><{tag}>{"x"*n}</{tag}></coin>')
    for kind, count in itertools.product(('u8', 'u16', 'u32', 'u64', 'bool', 'ip4'), (1, 2, 4, 5, 8)):
        samples.append(f'<coin><v __type="{kind}" __count="{count}"/></coin>')
    for body in samples:
        doc = xml(body)
        p = parse(doc, base, 0x100000, 23)
        commands.append('Q ' + tokens(doc))
        expected.append(' '.join(map(str, stats(find(p, '/coin')))))
    counts = {'packed_stats': len(commands)}

    def check(config, options, slots=1, enabled=1, option_bytes=10240):
        nonlocal opt, next_block, fatal, reached, capacity
        reached = fatal = False
        rules.clear()
        requests.clear()
        allocs.clear()
        next_block = base + 0x200000
        # The supplied launcher uses flags 23, not the uncompressed-name
        # diagnostic flag 0x1017. The clone destination requires matching names.
        doc = parse(config, base, 0x100000, 23)
        arg = find(doc, '/ea3')
        coin = find(doc, '/ea3/pos/coin')
        assert arg
        capacity = option_bytes
        stat = stats(coin) if coin else None
        opt = parse(options, base + 0x100000, capacity, 7)
        client, events = arena + 2048, arena + 3072
        u.mem_write(client, bytes(156))
        u.mem_write(events, bytes(352))
        if enabled:
            put(client + 140, events)
        put(events + 304, 32)
        put(events + 300, arena + 4096)
        allocs[arena + 4096] = 128
        call(ea + 0x25330, client, arg, slots, capacity)
        commands.append(f'P {enabled} {slots} {capacity}\n' + tokens(config) + '\n' + tokens(options))
        if fatal:
            expected.append('ERROR')
            return
        assert reached and stat
        count = get(ea + 0x59482) & 255
        assert requests[:3] == [count * 24, stat[0], capacity]
        row = stat + [count, get(ea + 0x59480) & 255]
        for i in range(count):
            slot = get(ea + 0x59484) + 24 * i
            row.append(':'.join(str(get(slot + k) & 255) for k in (22, 20, 21)))
        row.append(get(events + 308))
        row.extend(label(get(get(events + 300) + i * 4)) for i in range(get(events + 308)))
        row.extend([len(rules), *rules])
        expected.append(' '.join(map(str, row)))

    capacity = 0

    def scalar(tag, value):
        return f'<{tag} __type="u8">{value}</{tag}>'

    def cabinet(player=1, ratio=1, price=2, other=1):
        return xml(
            '<coin>'
            + scalar('free', 0)
            + scalar('p', player)
            + scalar('ratio', ratio)
            + scalar('other', other)
            + scalar('price', price)
            + '</coin>'
        )

    def config(items):
        return xml('<ea3><pos><coin><freeplay_ref>/coin/free</freeplay_ref>' + items + '</coin></pos></ea3>')

    def throw(name, slot, field='ratio'):
        return (
            f'<{name}><type>throw</type><src>coin</src><event>test.coin</event>'
            + scalar('slot', slot)
            + f'<player_ref>/coin/p</player_ref><coin_credit_ref>/coin/{field}</coin_credit_ref></{name}>'
        )

    consume = '<start><type>consume</type><event>test.start</event><player_ref>/coin/p</player_ref><credit_ref>/coin/price</credit_ref></start>'
    service = '<service><type>throw</type><src>service</src><event>test.service</event><coin_event>/coin/input</coin_event></service>'
    full = consume + throw('input', 1) + service
    for ratio in range(35):
        check(config(full), cabinet(ratio=ratio))
    for slots, player in itertools.product((0, 1, 2, 255, 256), (0, 1, 2, 3)):
        check(config(full), cabinet(player=player), slots)
    for slot, other in itertools.product((0, 1, 2, 3), (1, 2, 8)):
        check(config(full + throw('other', slot, 'other')), cabinet(other=other), 2)
    for n in range(7):
        ref = '<coin_event>/coin/input</coin_event>'
        check(config(throw('input', 1) + service.replace(ref, ref * n)), cabinet())
    for item in (
        '',
        consume,
        service,
        full,
        consume.replace('consume', 'unknown'),
        consume.replace('/coin/p', '/missing'),
        consume.replace('<event>test.start</event>', ''),
        full.replace('src>coin', 'src>bad'),
        full.replace('/coin/input', '/coin/start'),
        '<nested>' + full.replace(service, '') + '</nested>',
    ):
        check(config(item), cabinet())
    for enabled in (0, 1):
        check(config(full), cabinet(), enabled=enabled)
        many = ''.join(consume.replace('start', f'item{i}') for i in range(68))
        check(config(many), cabinet(), enabled=enabled)
    check(xml('<ea3><pos/></ea3>'), cabinet())
    check(xml('<ea3><pos><coin/></pos></ea3>'), cabinet())
    for limit in (576, 672, 720, 903, 904, 911, 912, 913, 920, 928, 1024):
        check(config(full), cabinet(), option_bytes=limit)
    for length in (3, 4, 5, 7, 8, 11, 12, 15, 16, 19, 20):
        option_document = xml('<coin>' + scalar('free', 0) + '<note>' + 'a' * length + '</note></coin>')
        for limit in (767, 768, 776, 783, 784, 792, 800):
            check(config(''), option_document, option_bytes=limit)
    counts['synthetic_pos'] = len(commands) - sum(counts.values())
    # Read the selected cabinet, but persist no input strings or settings.
    cfg = (args.game_root / 'prop/ea3-config.xml').read_bytes()
    opts = (args.game_root / 'dev/nvram/coin.xml').read_bytes()
    root = ET.fromstring(cfg.decode('cp932'))
    check(
        cfg,
        opts,
        int(root.findtext('pos/nr_coinslot', '1')),
        int(root.findtext('option/pcbevent', '1')),
        int(root.findtext('pos/sz_opt_buf', '10240')),
    )
    assert expected[-1] != 'ERROR'
    counts['mounted_inputs'] = 1
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=120,
    )
    if result.returncode:
        raise RuntimeError('Native POS fixture failed')
    actual = result.stdout.splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (a, b) in enumerate(zip(actual, expected)):
        if a != b:
            diff = next((j for j, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            if i == len(expected) - 1:
                raise AssertionError(('cabinet comparison failed at index', diff))
            raise AssertionError((i, diff, a[diff : diff + 80], b[diff : diff + 80]))
    counts['rejected'] = expected.count('ERROR')
    with args.report.open('x', encoding='utf8') as fp:
        json.dump(
            dict(
                status='passed',
                source_sha256=hashes,
                **counts,
                limits='Original packed XML, stat, clone and POS setup up to bookkeeping entry. Input-reader, mounted option open, allocation, logging and lock fixtures. The native comparison consumes XML events; no writes or transactions.',
            ),
            fp,
            indent=2,
        )
    print('PASS AVS/EA3 POS comparisons', counts)


if __name__ == '__main__':
    main()

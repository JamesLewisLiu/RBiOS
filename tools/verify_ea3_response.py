"""Offline EA3 response comparison using synthetic XML and KBinXML.

With --executable, send one "expected_child hex_kbinxml" row per line to
--batch and compare "result transport status auxiliary lifetime" in decimal.
Without it, run the original readers only. Guard cases are intentional native
rejections and are counted separately from matches to the original.
"""

import argparse
from collections import Counter
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair


INVALID = (-10, 0, 0, 0, 0)
XML = b'<?xml version="1.0" encoding="Shift-JIS"?>'


def oracle(game_root):
    if not __debug__:
        raise RuntimeError('Assertions are required for the image hashes and instruction checks')
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, hashes, exports, arena, stack, end, put, get, _ = map_pair(game_root)
    request, method, buffer, source = arena, arena + 512, arena + 1024, arena + 4096
    work, capacity = 0x9000000, 0x100000
    u.mem_map(work, capacity)
    receiver, callback = end + 32, end + 64
    token, context = 0x150001, 0
    received = []

    def hook(uc, address, size, data):
        nonlocal context
        sp = uc.reg_read(UC_X86_REG_ESP)
        arg = get(sp + 4)
        result = 0
        # One synthetic descriptor for AVS property_mem_read's own memory
        # cursor. Leave the byte reader, property parser and lookups intact.
        if address == avs + 0x148F0:
            assert not context and arg == 21 and get(sp + 8) == 0
            context = get(sp + 12)
            assert (get(context), get(context + 4), get(context + 8)) == (source, get(buffer + 8), 0)
            result = token
        elif address == avs + 0x146C0:
            assert context and arg == token
            put(get(sp + 8), context)
            result = 1
        elif address == avs + 0x14700:
            assert context and arg == token
            context = 0
        elif address == receiver:
            assert arg == request and work <= get(sp + 8) < work + capacity
            received.append(get(sp + 8))
            result = get(method + 16)
        else:
            assert address in (exports[356], exports[358])  # Discard diagnostics.
        uc.reg_write(UC_X86_REG_EAX, result)
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EIP, get(sp))

    for address in (avs + 0x148F0, avs + 0x146C0, avs + 0x14700, receiver, exports[356], exports[358]):
        u.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    def run(offset, eax, edx, stop):
        sp = stack + 60000
        put(sp, end)
        u.reg_write(UC_X86_REG_ESP, sp)
        u.reg_write(UC_X86_REG_EAX, eax)
        u.reg_write(UC_X86_REG_EDX, edx)
        u.emu_start(ea + offset, stop, count=1000000)
        assert u.reg_read(UC_X86_REG_EIP) == stop, f'Instruction limit from EA3 +{offset:X}'
        return u.reg_read(UC_X86_REG_ESP)

    def read(raw, flags=0x1010, accept=None, initial=-15, transport=0):
        assert 0 < len(raw) <= 65536 - (source - arena)
        u.mem_write(source, raw)
        u.mem_write(buffer, struct.pack('<8I', source, len(raw), len(raw), work, capacity, 0, 0, flags))
        u.mem_write(request, bytes(440))
        put(request + 388, method)
        put(method + 12, receiver if accept is not None else 0)
        put(method + 16, int(bool(accept)))
        put(request + 396, callback)
        put(request + 400, initial)
        put(request + 404, transport)
        put(request + 420, request)
        put(request + 424, buffer)
        received.clear()
        # EA00 calls ECC0. Stop E920 at the callback entry, before any cleanup.
        assert run(0xEA00, buffer, request, end) == stack + 60004
        assert not context and len(received) == int(accept is not None)
        sp = run(0xE920, request, 0, callback)
        ret, owner, result, subcode, status, fault, expire, tail = struct.unpack(
            '<2Ii5I', u.mem_read(sp, 32)
        )
        assert (ret, owner, tail) == (ea + 0xE9BA, request, buffer)
        return result, subcode, status, fault, expire

    return read, hashes


def fixtures():
    """Return a group, expected child name and synthetic XML fragment."""
    for xml in ('<other/>', '<response/>', '<response fault="0"/>', '<response fault="27"/>'):
        yield 'envelope', 'echo', xml
    yield 'envelope', 'Echo_2', (
        '<response status="0" expire="1"><Echo_2 expire="23"><item status="7"/></Echo_2></response>'
    )
    # All combinations exercise absence, explicit zero and short-circuit order.
    for root, fault, status, expire in itertools.product(
        ('', ' fault="0"', ' fault="43"'), ('', ' fault="0"', ' fault="29"'),
        ('', ' status="0"', ' status="128"'), ('', ' expire="0"', ' expire="3600"')
    ):
        yield 'precedence', 'echo', f'<response{root}><echo{fault}{status}{expire}/></response>'
    # A field after a terminal error is never consulted.
    for xml in (
        '<response fault="43" status="1"><other/></response>',
        '<response><echo fault="29" status="bad"/></response>',
        '<response><echo status="128" expire="bad"/></response>',
        '<response status="1"><echo status="128"/></response>',
    ):
        yield 'short_circuit', 'echo', xml

    fields = ('<response fault="{}"><echo/></response>', '<response><echo fault="{}"/></response>',
              '<response><echo status="{}"/></response>', '<response><echo expire="{}"/></response>')
    for pattern in fields:
        for value in ('00', '000008', '2147483647', '2147483648', '4294967295', '0' * 30 + '1'):
            yield 'decimal', 'echo', pattern.format(value)
        for value in ('', ' ', ' 8', '0 ', '-1', '+0', 'garbage', '0x20', '0suffix', '3.5',
                      '4294967296', '9' * 31, '0' * 31 + '1'):
            yield 'guard_number', 'echo', pattern.format(value)
    for value in ('', '00', '128', '0suffix', '4294967296'):
        yield 'guard_root_status', 'echo', f'<response status="{value}"><echo expire="9"/></response>'
    for children in ('<Echo/>', '<echo/><echo status="5"/>', '<echo/><other/>', '<other/><echo/>',
                     '<echo __type="u8">1</echo>', '<echo __type="u8" __count="1">1</echo>'):
        yield 'guard_method', 'echo', f'<response>{children}</response>'


def reference(game_root):
    read, hashes = oracle(game_root)
    from kbinxml import KBinXML
    from lxml import etree

    # Decode failure and receiver decisions are outside inspect(Property).
    reply = XML + b'<response><echo expire="37"/></response>'
    boundary = dict(
        decode_failure=read(XML + b'<response>'),
        receiver_rejected=read(reply, accept=False),
        receiver_accepted=read(reply, accept=True),
        prior_transport_error=read(reply, accept=False, initial=-11, transport=503),
    )
    assert boundary['decode_failure'] == (-16, 0, 0, 0, 0)
    assert boundary['receiver_rejected'] == (-10, 0, 0, 0, 37)
    assert boundary['receiver_accepted'] == (0, 0, 0, 0, 37)
    assert boundary['prior_transport_error'] == (-11, 503, 0, 0, 37)

    rows, groups, results = [], Counter(), Counter()
    guard_results = Counter()
    for group, name, xml in fixtures():
        fragment = xml.encode('ascii')
        original = read(XML + fragment)
        assert original[0] in (0, -10, -17, -18), (xml, original)
        groups[group] += 1
        results[original[0]] += 1
        guarded = group.startswith('guard_')
        if guarded:
            assert original != INVALID, (xml, original)
            guard_results[original[0]] += 1
        target = INVALID if guarded else original
        tree = KBinXML(etree.fromstring(fragment))
        for packed, flags in ((True, 0x10), (False, 0x1010)):
            binary = tree.to_binary(encoding='cp932', compressed=packed)
            decoded = read(binary, flags)
            assert decoded == original, (xml, packed, original, decoded)
            rows.append((f'{name} {binary.hex()}', target, group))
    return rows, dict(
        dll_sha256=hashes,
        functions=['1000ECC0', '1000EA00', '1000E920'],
        callback_fields=['result', 'transport', 'status', 'auxiliary', 'lifetime'],
        xml_fixtures=sum(groups.values()),
        kbinxml_fixtures=len(rows),
        original_results=dict(results),
        groups=dict(groups),
        original_only=boundary,
        guard_original_results=dict(guard_results),
        parity_rows=sum(not group.startswith('guard_') for _, _, group in rows),
        guard_rows=sum(group.startswith('guard_') for _, _, group in rows),
        policy=(
            'Require one matching XRPC element and absent or exact zero root status for success. '
            'Present fault, method status and method expire require 1-31 ASCII digits fitting u32. '
            'Reject malformed fields with -10 when reached. Earlier faults and method status '
            'take precedence. Guard rows intentionally differ from EA3.'
        ),
        limits=(
            'Synthetic XML, packed and unpacked KBinXML through original AVS and EA3. '
            'Hooks supply one memory descriptor, discard diagnostics and simulate receiver decisions. '
            'Stop at the completion callback. '
            'Native comparison uses the same KBinXML bytes. Decode failure, receiver return and '
            'preexisting transport error are original-only. No transport, worker or game execution.'
        ),
    )


def compare(executable, rows):
    actual = subprocess.check_output(
        [str(executable), '--batch'], input=''.join(command + '\n' for command, _, _ in rows),
        text=True, timeout=120
    ).splitlines()
    if len(actual) != len(rows):
        raise AssertionError(f'Expected {len(rows)} response rows, received {len(actual)}')
    for index, ((command, target, group), line) in enumerate(zip(rows, actual), 1):
        expected = ' '.join(map(str, target))
        if line != expected:
            raise AssertionError(f'Row {index} {group} {command}\nexpected {expected}\nnative   {line}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-root', type=Path, required=True)
    parser.add_argument('--dependencies', type=Path, required=True)
    parser.add_argument('--executable', type=Path)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report and (args.report.exists() or args.report.resolve().is_relative_to(root)):
        parser.error('Use a fresh report path outside the original files')
    if args.executable and args.executable.resolve().is_relative_to(root):
        parser.error('Use a native comparison CLI outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    rows, report = reference(root)
    if args.executable:
        compare(args.executable.resolve(), rows)
    report['status'] = 'passed' if args.executable else 'reference_only'
    report['native_rows_compared'] = len(rows) if args.executable else 0
    if args.report:
        with args.report.open('x', encoding='utf8') as fp:
            json.dump(report, fp, indent=2)
            fp.write('\n')
    print('EA3 response', report['status'], report['xml_fixtures'], 'fixtures,',
          report['native_rows_compared'], 'native comparisons')


if __name__ == '__main__':
    main()

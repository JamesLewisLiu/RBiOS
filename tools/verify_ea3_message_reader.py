"""Run the hash-locked message.get reader on synthetic in-memory AVS properties.

With --executable, compare every update to Ea3ServiceListTests --batch.
Without it, only the isolated original instructions run. No client or transport.
"""

import argparse
from pathlib import Path
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair


def sequences():
    item = ('item', b'notice', b'-3', b'+10', b'\x82\xa0')
    other = ('other', None, None, None, None)
    empty = ('item', b'', b'', b'', None)
    yield [(1999, [item, other, item, empty]), (0, []), (0, [item]), (0, [other])]
    for key in range(1, 5):
        for value in (None, b'', b'1' * 31, b'2' * 32, b'3' * 33):
            changed = list(item)
            changed[key] = value
            yield [(9000, [item]), (1999, [empty, changed, item]), (0, [empty])]
    numbers = [b'  -3s', b'\t+12', b'007', b'-', b'none', b'0x10', b'4294967295',
               b'4294967296', b'-4294967297', b'9' * 31]
    for now in (0, 999, 1000, 4_294_967_295_999, 4_294_967_298_999, 2**64 - 1):
        yield [(now, [other] + [('item', b'n', a, b, None) for a, b in zip(numbers, numbers[::-1])])]
    for n in (4057, 4058, 4059, 4096):
        full = (*empty[:4], b'x' * n)
        yield [(5000, [item]), (0, [full]), (0, [full, empty]), (9000, [item])]
    yield [(1000, [empty] * 185), (2000, [empty] * 186), (3000, [item])]


def reference(root):
    if not __debug__:
        raise RuntimeError('Assertions are required for the image hashes and instruction checks')
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, hashes, exports, arena, stack, end, _, get, _ = map_pair(root)
    document, size = 0x9000000, 0x100000
    u.mem_map(document, size)
    work, buffer, text = arena + 128, arena + 12288, arena + 24000
    table = ea + 0x53FE8
    setup, writer, reader = (get(table + off) for off in (4, 8, 12))
    assert (setup, writer, reader) == (ea + 0x2A1B0, ea + 0x273D0, ea + 0x29E90)

    def call(address, *args):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<I' + 'I' * len(args), end, *args))
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(address, end, count=3000000)
        assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    # Substitute only the allocator, mutex, clock and diagnostic calls.
    hooks = {exports[k]: k for k in (15, 16, 17, 18, 47, 288, 291, 358)}

    def hook(uc, address, length, unused):
        nonlocal samples
        op = hooks[address]
        sp = uc.reg_read(UC_X86_REG_ESP)
        value = 0
        if op == 288:
            assert get(sp + 4) == 8232 and get(sp + 8) == 0
            uc.mem_write(buffer, bytes(8232))
            value = buffer
        elif op == 291:
            assert get(sp + 4) == buffer
        elif op == 15:
            value = 0x60004
        elif op == 47:
            assert get(sp + 4) == 0
            samples += 1
            value = now & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, now >> 32)
        uc.reg_write(UC_X86_REG_EAX, value)
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EIP, get(sp))

    for address in hooks:
        u.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    def node(parent, name, data=None):
        u.mem_write(arena, name.encode('ascii') + b'\0')
        if data is None:
            result = call(exports[145], 0 if parent else prop, parent, 1, arena)
        else:
            u.mem_write(text, data + b'\0')
            result = call(exports[145], 0, parent, 46, arena, text)
            assert result and call(exports[153], result) == len(data) + 1
        assert result
        return result

    def string(ptr):
        assert buffer <= ptr < buffer + 8232
        raw = bytes(u.mem_read(ptr, buffer + 8232 - ptr))
        return raw[:raw.index(0)].hex() or '-'

    # 1002B1D2 supplies a single null argument. The writer clears the
    # timestamp and omits the optional model attribute on this path.
    prop = call(avs + 0xB080, 0x1017, document, size)
    method = node(0, 'message')
    u.mem_write(work, b'\xff' * 8 + bytes(4))
    assert call(setup, work, work + 8) == 1 and not get(work)
    assert call(writer, work, method) == 1 and not get(work + 4)
    u.mem_write(arena, b'model@\0')
    assert not call(exports[144], 0, method, arena)

    commands, expected, updates, accepted = [], [], 0, 0
    for sequence in sequences():
        assert call(ea + 0x27070, 4096) == 0 and get(ea + 0x59540) == buffer
        parts, output = ['P'], []
        for now, items in sequence:
            prop = call(avs + 0xB080, 0x1017, document, size)
            assert prop
            method = node(0, 'message')
            parts.extend((now, len(items)))
            for tag, *values in items:
                child = node(method, tag)
                parts.append(tag)
                for name, value in zip(('name@', 'start@', 'end@', 'data@'), values):
                    parts.append('-' if value is None else value.hex() or '_')
                    if value is not None:
                        node(child, name, value)
            samples = 0
            previous = get(buffer + 32)
            assert call(ea + 0x27020) == 0
            ok = call(reader, work, method)
            assert ok in (0, 1) and samples == 1 and get(work + 4) == ((now // 1000) & 0xFFFFFFFF)
            call(ea + 0x26FB0, ok)
            updates += 1
            accepted += ok
            active = get(buffer + 32)
            assert active == (previous ^ ok)
            state = [ok, active]
            for bank in (buffer, buffer + 16):
                assert not get(bank + 8) and not get(bank + 12)
                state.extend((get(get(bank) + 8), get(get(bank) + 12)))
            output.append('[' + ','.join(map(str, state)) + ']')
            record = get(buffer + 16 * active + 4)
            while record:
                nxt, key, data, start, stop = struct.unpack('<5I', u.mem_read(record, 20))
                output.append(f'{string(key)},{string(data)},{start},{stop};')
                record = nxt
        call(ea + 0x27050)
        assert not get(ea + 0x59540)
        commands.append(' '.join(map(str, parts)))
        expected.append(''.join(output))
    print(hashes)
    print(f'{len(commands)} original sequences, {updates} updates, {accepted} published')
    return commands, expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-root', type=Path, required=True)
    parser.add_argument('--dependencies', type=Path,
                        default=Path(__file__).resolve().parents[1] / '.tools')
    parser.add_argument('--executable', type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.dependencies.resolve()))
    commands, expected = reference(args.game_root)
    if args.executable:
        actual = subprocess.check_output(
            [str(args.executable), '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=120
        ).splitlines()
        assert len(actual) == len(expected)
        for i, (native, original) in enumerate(zip(actual, expected)):
            assert native == original, (i, commands[i][:100], native[:120], original[:120])
        print('PASS native message reader and both buffer banks')


if __name__ == '__main__':
    main()

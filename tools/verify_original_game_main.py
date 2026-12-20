"""Pair original MBR application construction, timer/region setup and display decisions with native C++."""

import argparse
import hashlib
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys


def main():
    if not __debug__:
        raise RuntimeError('Assertions are required for instruction comparisons')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / key).resolve())
        for key in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a new report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_ECX,
        UC_X86_REG_EIP,
        UC_X86_REG_ESI,
        UC_X86_REG_ESP,
    )

    raw = (args.game_root / 'modules/reflecbeat.dll').read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    assert digest == 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
    pe = pefile.PE(data=raw)
    image = pe.get_memory_mapped_image()
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(base, (len(image) + 4095) & ~4095)
    u.mem_write(base, image)
    stack = 0x60040000
    end = 0x6004F000
    imports = 0x60044000
    u.mem_map(0, 4096)
    u.mem_map(0x60000000, 0x50000)

    def get(addr):
        return struct.unpack('<I', u.mem_read(addr, 4))[0]

    def put(addr, val):
        u.mem_write(addr, struct.pack('<I', val & 0xFFFFFFFF))

    def words(addr, count):
        return list(struct.unpack('<' + 'I' * count, u.mem_read(addr, 4 * count)))

    ops = {
        0x10033A90: 'clear',
        0x1003063D: 'crt-seed',
        0x100A5780: 'window',
        0x10169040: 'construct',
        0x1016A600: 'init',
        0x10024342: 'graphics',
        0x1002F823: 'log',
        0x1002F35D: 'allocate',
        0x1002BAE0: 'white-source',
        0x10063380: 'paths',
        0x10062B10: 'search',
        0x1016A190: 'game-data',
        0x10169D00: 'loop',
        0x10169A70: 'teardown',
    }
    for idx, (iat, name) in enumerate(
        [
            (0x10189224, 'module'),
            (0x101892DC, 'begin'),
            (0x101892E0, 'end'),
            (0x1018930C, 'time'),
            (0x10189228, 'sleep'),
            (0x101892A0, 'area'),
            (0x10189290, 'move'),
            (0x10189298, 'close'),
            (0x10189294, 'bind'),
        ]
    ):
        ptr = imports + 16 * idx
        put(iat, ptr)
        ops[ptr] = name
    api, device, texture = 0x60001000, 0x60002000, 0x60003000
    hwnd = 0x4123
    # Test-only COM interfaces. The original code still fills the presentation
    # block, issues each call, builds the actual rendering/white quads and
    # decides whether to enter the game-data caller.
    for obj, methods in [
        (api, {24: 'modes', 56: 'caps', 64: 'device'}),
        (
            device,
            {
                228: 'state',
                172: 'black',
                164: 'scene',
                168: 'finish',
                68: 'present',
                188: 'viewport',
                92: 'texture',
                116: 'depth',
                152: 'get-color',
                160: 'get-depth',
                144: 'readback',
            },
        ),
        (texture, {68: 'level', 72: 'surface'}),
    ]:
        put(obj, obj + 256)
        for offset, name in methods.items():
            ptr = imports + 16 * len(ops)
            put(obj + 256 + offset, ptr)
            ops[ptr] = name
    record = 0

    def hook(uc, addr, size, unused):
        nonlocal record
        sp = uc.reg_read(UC_X86_REG_ESP)
        op = ops[addr]
        v = 0
        pop = 0
        arg = lambda i: get(sp + 4 * i)
        if op != 'clear':
            seq.append(op)
        if op == 'module':
            assert bytes(uc.mem_read(arg(1), 16)).split(b'\0')[0] == b'reflecbeat.dll'
            v = base
            pop = 4
        elif op == 'construct':
            record = arg(1)
            return
        elif op == 'init':
            assert record == uc.reg_read(UC_X86_REG_EAX) and arg(1) == base
            assert (
                get(record) == 0x1028CCF8
                and get(record + 8) == 0x102926F0
                and get(record + 132) == 0x1028CD00
            )
            assert get(0x12478AE4) == record + 132 and not any(uc.mem_read(0x12478AE8, 1024))
            assert not any(uc.mem_read(record + 12, 112)) and not any(uc.mem_read(record + 136, 15))
            return
        elif op == 'clear':
            assert arg(2) == 0 and arg(3) <= 1024
            uc.mem_write(arg(1), bytes(arg(3)))
            v = arg(1)
        elif op in ('begin', 'end'):
            assert arg(1) == 1
            pop = 4
        elif op == 'time':
            v = ticks.pop(0)
        elif op == 'crt-seed':
            assert arg(1) == (tick + 7) & 0xFFFFFFFF
        elif op == 'sleep':
            assert arg(1) == 3000 and arg(2) == 0
            pop = 8
        elif op == 'window':
            assert uc.reg_read(UC_X86_REG_EAX) == base and uc.reg_read(UC_X86_REG_ECX) == record + 8
            window.extend([arg(1), arg(2), arg(3) & 255])
            pop = 12
            v = hwnd if branch else 0
        elif op == 'area':
            assert arg(1) == 48
            uc.mem_write(arg(3), struct.pack('<4I', 0, 0, 900, 1360))
            pop = 16
            v = 1
        elif op == 'move':
            assert arg(1) == hwnd and arg(5) == 1360
            pop = 24
            v = 1
        elif op == 'graphics':
            assert arg(1) == 32
            v = 0 if branch == 1 else api
            pop = 4
        elif op == 'log':
            pass
        elif op == 'modes':
            assert arg(1) == api and arg(3) == 22
            pop = 12
        elif op == 'caps':
            assert arg(1) == api
            pop = 16
        elif op == 'device':
            assert arg(1) == api and arg(4) == hwnd and arg(6) == 0x10A57F10
            calls.append((arg(3), arg(5)))
            pop = 28
            if len(calls) == branch - 2:
                put(arg(7), device)
            else:
                v = 0x80004005
        elif op == 'close':
            assert arg(1) == hwnd and arg(2) == 16
            pop = 16
            v = 1
        elif op == 'state':
            states.append((arg(2), arg(3)))
            pop = 12
        elif op == 'black':
            assert arg(4) == 3 and arg(5) == 0xFF000000 and arg(6) == 0x3F800000
            pop = 28
        elif op in ('scene', 'finish'):
            pop = 4
        elif op == 'present':
            pop = 20
        elif op == 'viewport':
            assert words(arg(2), 6) == [0, 0, 768, 1360, 0, 0x3F800000]
            pop = 8
        elif op == 'allocate' and arg(1) == 4:
            assert trace == list('0FA1M2')
            v = 0x60021000
            put(v, 0xFFFFFFFF)
        elif op == 'allocate':
            assert arg(1) in (760, 332)
            v = 0x60005000 if arg(1) == 760 else 0x60006000
            uc.mem_write(v, bytes(arg(1)))
        elif op == 'texture':
            assert [arg(2), arg(3), arg(4), arg(5), arg(6)] == [768, 1360, 1, 1, 21]
            put(arg(8), texture)
            pop = 36
        elif op == 'level':
            assert arg(1) == texture
            put(arg(3) + 24, 768)
            put(arg(3) + 28, 1360)
            pop = 12
        elif op == 'surface':
            put(arg(3), 0x60004000)
            pop = 12
        elif op == 'depth':
            assert [arg(2), arg(3), arg(4)] == [768, 1360, 75]
            put(arg(8), 0x60004100)
            pop = 36
        elif op == 'get-color':
            put(arg(3), 0x60004200)
            pop = 12
        elif op == 'get-depth':
            put(arg(2), 0x60004300)
            pop = 8
        elif op == 'white-source':
            v = 0x60010000
        elif op == 'readback':
            assert [arg(2), arg(3), arg(4), arg(5)] == [768, 1360, 21, 2]
            put(arg(6), 0x60004400)
            pop = 28
        elif op == 'bind':
            assert arg(1) == hwnd and arg(3) == record
            v = 1
            pop = 12
        elif op in ('paths', 'search'):
            pass
        elif op == 'game-data':
            assert u.reg_read(UC_X86_REG_ECX) == record and u.mem_read(record + 150, 1)[0] == 1
            u.emu_stop()
            return
        else:
            raise AssertionError(op)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4 + pop)
        uc.reg_write(UC_X86_REG_EAX, v)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)
    commands = []
    expected = []
    for dest, mode, tick, branch in itertools.product(
        'JAKCBX', range(5), (0, 1, 123456789, 0xFFFFFFFF), range(6)
    ):
        seq = []
        ticks = [tick, (tick + 7) & 0xFFFFFFFF]
        record = 0
        window = []
        calls = []
        states = []
        u.mem_write(0x12478AE8, b'\xff' * 1024)
        u.mem_write(0x102AEDD0, dest.encode())
        put(0x124769FC, mode)
        put(0x102AEDC8, 3)
        put(0, 0)
        put(stack, end)
        u.reg_write(UC_X86_REG_ESP, stack)
        try:
            u.emu_start(0x10168AA0, end, count=50000)
        except Exception as ex:
            raise RuntimeError(
                f'Game application case {len(commands)}, PC {u.reg_read(UC_X86_REG_EIP):08X}, {seq[-6:]}'
            ) from ex
        assert seq[:9] == [
            'module',
            'begin',
            'construct',
            'init',
            'time',
            'time',
            'crt-seed',
            'sleep',
            'window',
        ]
        assert calls == [(1, 132), (1, 36), (2, 68)][: len(calls)]
        result = -1
        if branch <= 2:
            result = u.reg_read(UC_X86_REG_EAX)
            assert u.reg_read(UC_X86_REG_EIP) == end and result == 1100 + branch and not get(0x12478AE4)
            assert seq[-1] == 'end' and ('close' in seq) == bool(branch)
        row = [
            get(0x12478FF0),
            get(0x102AEDC8),
            *words(0x10371FD0, 4),
            (tick + 7) & 0xFFFFFFFF,
            *window,
            len(calls),
            result,
        ]
        if branch > 2:
            assert u.reg_read(UC_X86_REG_EIP) == 0x1016A190 and seq[-4:] == [
                'bind',
                'paths',
                'search',
                'game-data',
            ]
            assert states == [(22, 1), (137, 0), (27, 1), (19, 5), (20, 6), (7, 0), (14, 0), (52, 1)]
            assert seq.count('texture') == seq.count('depth') == 2
            presentation = words(0x10A57F10, 14)
            assert presentation[7] == hwnd
            presentation[7] = 1
            render = get(0x10A57DD8)
            white = get(0x10A57DD0)
            row.extend(
                [*presentation, *words(render + 196, 28), *words(render + 516, 28), *words(white + 132, 28)]
            )
        commands.append(f'{dest} {mode} {tick} {branch}')
        expected.append(' '.join(map(str, row)))
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=90,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:200])
    actual = result.stdout.splitlines()
    assert len(actual) == len(expected)
    for i, (original, native) in enumerate(zip(expected, actual)):
        if original != native:
            diff = [
                (index, x, y) for index, (x, y) in enumerate(zip(original.split(), native.split())) if x != y
            ]
            raise AssertionError(f'Game application case {commands[i]}: {diff[:6]}')
    # Pair the caller after the final auxiliary owner return. The actual
    # AVS getters and addfs validation run before isolated registration and
    # mount results. The original never branches on the addfs return.
    dll = (args.game_root / 'modules/libavs-win32.dll').read_bytes()
    assert (
        hashlib.sha256(dll).hexdigest() == 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91'
    )
    avs = pefile.PE(data=dll).get_memory_mapped_image(ImageBase=0x18000000)
    u.mem_map(0x18000000, (len(avs) + 4095) & ~4095)
    u.mem_write(0x18000000, avs)
    for addr, target in [
        (0x10189630, 0x18027FF0),
        (0x1018962C, 0x18029080),
        (0x10189774, 0x18029510),
        (0x10189778, 0x1801B2D0),
    ]:
        put(addr, target)

    def text_at(p):
        return bytes(u.mem_read(p, 64)).split(b'\0', 1)[0]

    def storage(uc, pc, size, unused):
        sp = uc.reg_read(UC_X86_REG_ESP)
        arg = lambda i: get(sp + 4 * i)
        v = 0
        if pc == 0x18027FF0:
            trace.append('F')
            return
        if pc == 0x10001040:
            assert arg(2) == 256
            msg = text_at(arg(3)) % arg(4)
            assert msg == [b'[00]Boot/GameData', b'[01]Boot/FileCache', b'[02]Boot/mount'][arg(4)]
            uc.mem_write(arg(1), msg + b'\0')
            v = len(msg)
        elif pc == 0x10065320:
            trace.append(str(int(text_at(arg(1))[1:3])))
        elif pc == 0x180433C0:
            fs = arg(1)
            assert fs == 0x18077B8C and text_at(get(fs)) == b'ramfs'
            assert (
                get(fs + 4) == 0xA94BEE7C
                and all(words(get(fs + 8), 27))
                and words(fs + 12, 4) == [0, 40, 12, 3]
            )
            v = registered
            trace.append('A')
        elif pc == 0x1801B2D0:
            assert [text_at(arg(i)) for i in (1, 2, 3)] == [b'/e_drive', b'e:/', b'fs'] and not arg(4)
            v = mounted
            trace.append('M')
        else:
            raise AssertionError(pc)
        uc.reg_write(UC_X86_REG_EAX, v & 0xFFFFFFFF)
        uc.reg_write(UC_X86_REG_EIP, arg(0))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    for address in (0x10001040, 0x10065320, 0x18027FF0, 0x180433C0, 0x1801B2D0):
        u.hook_add(UC_HOOK_CODE, storage, begin=address, end=address)
    storage_cases = []
    storage_expected = []
    for registered, mounted in itertools.product((-2147024879, -1, 0, 37), (-2147024884, -1, 0, 1, 114)):
        trace = []
        record = 0x60023000
        put(record + 140, 0)
        put(0x12477E80, 0)
        u.reg_write(UC_X86_REG_ESI, record)
        u.reg_write(UC_X86_REG_ESP, stack)
        stop = 0x1016A2BA if mounted > 0 else 0x1016A5CE
        u.emu_start(0x1016A1F1, stop, count=8000)
        assert u.reg_read(UC_X86_REG_EIP) == stop
        if mounted > 0:
            assert get(0x12477E80) == 0x60021000 and not get(0x60021000) and not get(record + 140)
        else:
            assert not get(0x12477E80) and get(record + 140) == 3
        storage_cases.append(f'{registered} {mounted}')
        storage_expected.append(''.join(trace) + ' ' + str(-1 if mounted > 0 else 1100 + get(record + 140)))
    paired = subprocess.run(
        [str(args.executable), '--storage'],
        input='\n'.join(storage_cases) + '\n',
        text=True,
        capture_output=True,
        timeout=60,
        check=True,
    )
    assert paired.stdout.splitlines() == storage_expected
    counts = dict(
        cases=len(commands),
        storage_cases=len(storage_cases),
        window_failures=120,
        interface_failures=120,
        device_failures=120,
        device_successes=360,
    )
    report = dict(
        status='passed',
        dll_sha256=digest,
        **counts,
        limits='Original wrapper, application construction, seeds, display mode, device attempts, render states and quad records. Isolated OS, CRT, allocation and D3D fixtures. The display comparison stops at the game-data call. A second comparison runs the later file cache and mount caller up to network initialization or error 3, with isolated OS allocation, registration and mount results.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS original game main comparisons', counts)


if __name__ == '__main__':
    main()

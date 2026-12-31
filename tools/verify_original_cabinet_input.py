"""Compare cabinet input, touch buttons, TEST masks and error actions in isolated memory."""

import argparse
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'


def compare(args, module, raw):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EIP as IP,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EAX as AX,
        UC_X86_REG_EBX as BX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_EDX as DX,
        UC_X86_REG_ESI as SI,
        UC_X86_REG_FPCW,
    )

    image = pefile.PE(data=raw).get_memory_mapped_image()
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    u.mem_map(0x40000000, 0x100000)
    stack, end = 0x40030000, 0x40040000
    driver, keys, page, buttons = 0x40001000, 0x40002000, 0x40003000, 0x40004000
    touch, contacts, event = 0x40008000, 0x40009000, 0x4000A000
    expected, commands = [], []
    counts = {}

    def get(addr):
        return struct.unpack('<I', u.mem_read(addr, 4))[0]

    def put(addr, value):
        u.mem_write(addr, struct.pack('<I', value & 0xFFFFFFFF))

    def text(addr):
        return bytes(u.mem_read(addr, 64)).split(b'\0')[0]

    def call(pc, *values):
        u.reg_write(SP, stack)
        for i, x in enumerate((end, *values)):
            put(stack + 4 * i, x)
        try:
            u.emu_start(pc, end, count=150000)
        except Exception as ex:
            raise RuntimeError('Stopped at ' + hex(u.reg_read(IP))) from ex
        assert u.reg_read(IP) == end
        return u.reg_read(AX)

    def hook(addr, fn, pop=0):
        def cb(uc, pc, n, ctx):
            sp = uc.reg_read(SP)
            ret = fn(lambda i: get(sp + 4 * i))
            uc.reg_write(AX, (ret or 0) & 0xFFFFFFFF)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, get(sp))

        u.hook_add(UC_HOOK_CODE, cb, begin=addr, end=addr)

    def row(name, inputs, outputs):
        commands.append(' '.join(map(str, (name, *inputs))))
        expected.append(' '.join(map(str, outputs)))
        counts[name] = counts.get(name, 0) + 1

    # Original TEST object constructors and the exact five +88 calls, with
    # no global touch list yet. The CRT boundaries only service these objects.
    allocated = []

    def allocate(a):
        assert a(1) == 180 and len(allocated) < 5
        allocated.append(buttons + len(allocated) * 192)
        return allocated[-1]

    def copy(a):
        data = text(a(3))
        assert len(data) < a(2) == 64
        u.mem_write(a(1), data + b'\0')

    def clear(a):
        assert a(3) == 64 and not a(2)
        u.mem_write(a(1), bytes(64))
        return a(1)

    hook(0x1002F35D, allocate)
    hook(0x100307FE, copy)
    hook(0x10033A90, clear)
    put(0x12479034, driver)
    put(0x10A74358, keys)
    put(keys + 4, 1)
    put(0x1247901C, touch)
    put(touch + 212, contacts)
    u.reg_write(CX, page)
    assert call(0x100DD7C0, 0) & 255
    u.reg_write(AX, page)
    u.reg_write(BX, 0x103671DC)
    call(0x100DCBA0)
    assert len(allocated) == 5
    enabled = []
    for i, obj in enumerate(allocated):
        assert get(page + 108 + 4 * i) == obj and get(obj) == 0x102942F4
        x, y, w, h = struct.unpack('<4i', u.mem_read(obj + 16, 16))
        assert w == h == 64
        enabled.append(u.mem_read(obj + 12, 1)[0])
        assert enabled[i] == u.mem_read(obj + 44, 1)[0]
        row('layout', [i], [text(obj + 108).decode('ascii'), x, y, enabled[i]])
        for dx in (-1, 0, 1, 32, 63, 64, 65):
            for dy in (-1, 0, 1, 32, 63, 64, 65):
                u.reg_write(AX, obj)
                u.reg_write(DX, x + dx)
                u.reg_write(SI, y + dy)
                row('hit', [i, x + dx, y + dy], [call(0x1005EDB0) & 255])
    assert enabled == [1, 1, 0, 0, 1]
    for age in [*range(256), 0x7FFFFFFE, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF]:
        u.reg_write(CX, age)
        row('repeat', [age], [call(0x10066170) & 255])

    # Supply two device port bytes and two stock deltas, but no real handles.
    def stock(a):
        order.append('stock')
        u.mem_write(a(1), struct.pack('<H', coins[0]))
        u.mem_write(a(2), struct.pack('<H', coins[1]))

    def read(a):
        order.append(a(1))
        return ports[a(1)]

    for n, (iat, fn) in enumerate(
        ((0x1018935C, lambda a: order.append('update')), (0x10189350, stock), (0x10189354, read))
    ):
        addr = end + 16 * (n + 1)
        put(iat, addr)
        hook(addr, fn)

    def hardware(first, second, c0, c1):
        nonlocal coins, ports
        order.clear()
        coins = (c0, c1)
        ports = (first, second)
        u.reg_write(CX, driver)
        call(0x1005AE80)
        assert order == ['update', 'stock', 0, 1]
        u.reg_write(CX, keys)
        call(0x1005C0D0)

    coins = ports = None
    order = []
    rng = random.Random(0x1005AC60)
    samples = [(a, b) for a in range(256) for b in (0, 4, 32, 36)]
    samples += [(a, 0) for a in (0, 2, 8, 10, 2, 0) for _ in range(150)]
    samples += [(rng.randrange(256), rng.randrange(256)) for _ in range(1800)]
    for first, second in samples:
        c0, c1 = rng.randrange(65536), rng.randrange(65536)
        hardware(first, second, c0, c1)
        virtual = tuple(rng.randrange(32) for _ in range(3))
        for i, obj in enumerate(allocated):
            for j, offset in enumerate((93, 92, 94)):
                u.mem_write(obj + offset, bytes([(virtual[j] >> i) & 1]))
        u.mem_write(0x12477D3C, bytes(12))
        u.reg_write(SI, page)
        call(0x100DCD80)
        driver_fields = struct.unpack('<6I', u.mem_read(driver + 4, 24))
        translated = struct.unpack('<3I', u.mem_read(keys + 8, 12))
        merged = struct.unpack('<3I', u.mem_read(0x12477D3C, 12))
        row(
            'raw', [first, second, c0, c1, *virtual], [*driver_fields, call(0x1005C310), *translated, *merged]
        )

    # 1005EE10 executes against the actual 64-byte contact slots. The CPU
    # handles strict hit tests, acquisition, repeat, release and button priority.
    u.mem_write(driver, bytes(32))
    u.mem_write(keys + 8, bytes(12))
    for obj in allocated:
        u.mem_write(obj + 92, bytes(8))
    previous = 0
    sequence = []
    for chord in (8, 16, 128, 1, 2, 3, 4, 0x9F, 0x1B):
        sequence.extend([0, chord] + [chord] * 151 + [0])
    sequence.extend(rng.randrange(256) & 0x9F for _ in range(300))
    for mask in sequence:
        hardware((2 if mask & 1 else 0) | (8 if mask & 2 else 0), 0, int(bool(mask & ~previous & 4)), 0)
        for i, obj in enumerate(allocated):
            u.reg_write(CX, obj)
            call(0x1005EB60)
            flag = 8 << i
            if not (mask | previous) & flag:
                continue
            assert enabled[i]
            kind = 1 if not mask & flag else 0 if not previous & flag else 2
            slot = contacts + i * 64
            put(slot + 4, 1)
            put(slot + 8, i + 1)
            put(slot + 28, get(obj + 16) + 32)
            put(slot + 32, get(obj + 20) + 32)
            put(slot + 36, {0: 1, 1: 4, 2: 2}[kind])
            put(slot + 56, 0)
            put(slot + 60, 0)
            put(event, kind)
            put(event + 4, i + 1)
            u.reg_write(CX, obj)
            call(0x1005EE10, event)
        virtual = [
            sum((u.mem_read(obj + off, 1)[0] & 1) << i for i, obj in enumerate(allocated))
            for off in (93, 92, 94)
        ]
        u.reg_write(CX, page)
        call(0x100DCF60, 0, 0)
        merged = struct.unpack('<3I', u.mem_read(0x12477D3C, 12))
        row('panel', [mask], [*virtual, *merged, get(driver + 4)])
        previous = mask

    # TEST sprite controls own logical contacts after cabinet calibration.
    # Exercise the PE callbacks including movement, capture and release before
    # sampling the same three words read by the active page.
    u.mem_write(keys + 8, bytes(12))
    flags = event + 256
    u.mem_write(flags, bytes([1] * 5))
    u.reg_write(AX, page)
    u.reg_write(BX, flags)
    call(0x100DCBA0)
    for obj in allocated:
        put(obj + 36, 0)
        u.mem_write(obj + 92, bytes(8))
        assert not get(obj + 48) and not get(obj + 52)
    centers = [(get(obj + 16) + 32, get(obj + 20) + 32) for obj in allocated]

    def surface(points, event_id, kind):
        u.mem_write(contacts, bytes(15 * 64))
        args = [31, 0 if kind == 1 else len(points)]
        for index, (identifier, x, y, claimed) in enumerate(points):
            slot = contacts + 64 * index
            put(slot + 4, 1)
            put(slot + 8, identifier)
            put(slot + 28, x)
            put(slot + 32, y)
            put(slot + 36, (1, 4, 2, 2)[kind])
            put(slot + 60, claimed)
            if kind != 1:
                args.extend((identifier, x, y, int(kind == 0), claimed))
        put(event, kind)
        put(event + 4, event_id)
        for obj in allocated:
            u.reg_write(CX, obj)
            call(0x1005EB60)
            u.reg_write(CX, obj)
            call(0x1005EE10, event)
        u.reg_write(CX, page)
        call(0x100DCF60, 0, 0)
        row('surface', args, struct.unpack('<3I', u.mem_read(0x12477D3C, 12)))

    for i, (x, y) in enumerate(centers):
        # ID zero is valid. Try all four strict edges, blocked points, and
        # both the first repeat and accelerated repeat windows.
        for dx, dy, claimed in ((-32, 0, 0), (32, 0, 0), (0, -32, 0),
                                (0, 32, 0), (0, 0, 1), (31, 31, 0)):
            points = [(i, x + dx, y + dy, claimed)]
            surface(points, i, 0)
            surface(points, i, 1)
        points = [(i, x, y, 0)]
        surface(points, i, 0)
        for _ in range(144):
            surface(points, i, 2)
        surface([(i, x - 32, y, 0)], i, 3)
        surface(points, i, 3)
        surface(points, i, 1)
        # Check which ID survives a contested press, including equal distance.
        for offset, winner in ((0, 23), (7, 17)):
            pair = [(17, x - 7, y, 0), (23, x + offset, y, 0)]
            surface(pair, 17, 0)
            assert get(allocated[i] + 32) == winner
            surface([(winner, x, y, 0)], winner, 2)
            surface([(winner, x, y, 0)], winner, 1)

    # Read-only dispatch boundary: record each +36 request without running a
    # scene or returning a successful transition. Never alter a policy row.
    scene, vt, callback = 0x40010000, 0x40011000, 0x40012000
    put(scene, vt)
    put(scene + 44, callback)
    put(callback + 40, 1)
    put(0x12479858, 0x1029043C)
    put(vt + 36, end + 96)
    requested = []

    def route(a):
        assert a(1) == 2 and a(2) == 0
        requested.append(True)

    hook(end + 96, route, 8)
    for code in [*range(32), 0xFFFFFFFF]:
        put(0x12479870, code)
        for region in range(4):
            put(0x102AEDC8, region)
            for pressed in range(8):
                put(driver + 12, pressed)
                u.mem_write(0x10A57F52, b'\0')
                requested.clear()
                u.reg_write(CX, scene)
                call(0x100EAC50, 0)
                assert len(requested) <= 1
                went_to_test = u.mem_read(0x10A57F52, 1)[0]
                row('error', [code, region, pressed], [1 if went_to_test else 2 if requested else 0])
                if code == 1:
                    assert not requested and not went_to_test
    # 10062670 writes four single-precision coefficients. Run 10061BB0
    # over full multi-contact batches with the original truncation helper.
    owner = 0x40080000
    u.reg_write(UC_X86_REG_FPCW, 0x37F)
    grid = [(x, 1360 - (760-y)*1360//760)
            for x in range(8, 768, 8) for y in range(5, 760, 5)]
    cases = [
        ((0, 0, 768, 1360, 38, 0, 730, 1360), grid),
        ((0, 0, 768, 1360, 0, 0, 768, 1360), grid[::53]),
        ((100, 200, 20, 40, 30, 60, 10, 20), grid[::61]),
        ((0, 0, 768, 1360, 750, 1340, 25, 15), grid[::67]),
    ]
    for calibration, samples in cases:
        u.reg_write(AX, owner + 164)
        u.reg_write(DX, calibration[6])
        u.reg_write(CX, calibration[7])
        call(0x10062670, *calibration[:6])
        assert struct.unpack('<8i', u.mem_read(owner+180, 32)) == calibration
        coefficients = struct.unpack('<4I', u.mem_read(owner+164, 16))
        for start in range(0, len(samples), 15):
            batch = samples[start:start+15]
            put(owner+220, len(batch))
            for j, point in enumerate(batch):
                u.mem_write(owner+224+8*j, struct.pack('<2i', *point))
            u.reg_write(SI, owner)
            call(0x10061BB0)
            for j, point in enumerate(batch):
                xy = struct.unpack('<2i', u.mem_read(owner+224+8*j, 8))
                row('calibrate', (*calibration, *point), (*coefficients, *xy))

    actual = subprocess.check_output(
        [str(args.executable), '--batch', str(module)],
        input='\n'.join(commands) + '\n',
        text=True,
        timeout=30,
    ).splitlines()
    for i, (native, reference) in enumerate(zip(actual, expected, strict=True)):
        if native != reference:
            raise AssertionError((i, commands[i], native, reference))
    return counts


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to(root / name) for name in ('modules', 'data', 'dev', 'prop')
    ):
        raise ValueError('Use a fresh report away from the original inputs')
    module = root / 'modules/reflecbeat.dll'
    raw = module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    sys.path.insert(0, str(args.dependencies.resolve()))
    counts = compare(args, module, raw)
    with args.report.open('x', encoding='utf8') as f:
        json.dump(
            dict(
                status='passed',
                game_sha256=GAME,
                **counts,
                limits='Isolated original driver, touch and TEST merge instructions. Port bytes, stock deltas, contact slots and dispatch sinks are test fixtures. No cabinet hardware, credits, card, server or scene transition.'
            ),
            f,
            indent=2,
        )
        f.write('\n')
    print('PASS original cabinet controls and error routing', counts)


if __name__ == '__main__':
    main()

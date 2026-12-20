"""Isolated comparison of font startup, preload order, glyph registration and atlas layout."""

import argparse
from pathlib import Path
import hashlib
import json
import random
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'


def digest(data):
    return hashlib.md5(data, usedforsecurity=False).hexdigest()


def compare(args, raw):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EIP as IP,
        UC_X86_REG_FPCW,
    )

    data = pefile.PE(data=raw).get_memory_mapped_image()
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(data) + 4095) & ~4095)
    u.mem_write(0x10000000, data)
    u.mem_map(0x40000000, 0x2000000)
    stack = 0x40040000
    end = 0x40050000
    pool = 0x40100000
    stub = end + 16
    device = 0x40060000
    texture = 0x40061000
    atlas = 0x50000000
    probe = 0x40062000
    owner = 0x103785E8
    u.mem_map(atlas, 4096 * 4096 * 4)

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def text(p, n=128):
        return bytes(u.mem_read(p, n)).split(b'\0', 1)[0]

    def wide(p):
        data = bytes(u.mem_read(p, 65536))
        end = next(i for i in range(0, 65536, 2) if data[i] == data[i + 1] == 0)
        return data[:end]

    def call(pc, *args):
        u.reg_write(SP, stack)
        u.reg_write(UC_X86_REG_FPCW, 0x27F)
        put(stack, end)
        for i, n in enumerate(args):
            put(stack + 4 * (i + 1), n)
        try:
            u.emu_start(pc, end, count=30000000)
        except Exception as e:
            raise RuntimeError('Font instructions stopped at ' + hex(u.reg_read(IP))) from e
        assert u.reg_read(IP) == end, hex(u.reg_read(IP))
        return u.reg_read(AX)

    def hook(p, fn, pop=0, iat=False):
        nonlocal stub
        if iat:
            put(p, stub)
            p = stub
            stub += 16

        def dispatch(uc, pc, size, ctx):
            sp = uc.reg_read(SP)
            v = fn(lambda i: get(sp + 4 * i))
            uc.reg_write(AX, (v or 0) & 0xFFFFFFFF)
            uc.reg_write(IP, get(sp))
            uc.reg_write(SP, sp + 4 + pop)

        u.hook_add(UC_HOOK_CODE, dispatch, begin=p, end=p)

    allocations = []

    def allocate(a):
        nonlocal pool
        n = a(1)
        p = pool
        pool += (n + 15) & ~15
        assert 0 < n < 0x400000 and pool < 0x41FF0000
        allocations.append(n)
        return p

    def fill(a):
        assert a(3) <= 0x4000000
        if a(3) == 0x4000000:
            assert a(1) == atlas and a(2) == 0
        else:
            u.mem_write(a(1), bytes([a(2) & 255]) * a(3))
        return a(1)

    def cat(a):
        old = text(a(1), a(2))
        part = text(a(3), 512)
        assert len(old) + len(part) < a(2)
        u.mem_write(a(1) + len(old), part + b'\0')

    def convert(a):
        assert a(1) == 3 and not a(2)
        raw = text(a(3), 65536)
        decoded = raw.decode('cp932').encode('utf-16le') + b'\0\0'
        if a(5):
            assert a(6) * 2 == len(decoded) and a(4) == len(raw) + 1
            u.mem_write(a(5), decoded)
        return len(decoded) // 2

    file = b''
    opened = 0
    closed = 0
    faces = 0

    def op(a):
        nonlocal file, opened
        value = text(a(1), 256).decode('ascii')
        assert value.startswith('/data/') and a(2) == 1 and a(3) == 420
        path = args.game_root / value[1:]
        assert path.resolve() == path and path.resolve().is_relative_to(args.game_root / 'data')
        opened += 1
        file = path.read_bytes()
        return opened

    def stat(a):
        assert a(1) == opened
        put(a(2) + 28, len(file))
        return 1

    def read(a):
        assert a(1) == opened and a(3) == len(file)
        u.mem_write(a(2), file)
        return len(file)

    def close(a):
        nonlocal closed
        assert a(1) == opened
        closed += 1

    def register(a):
        nonlocal faces
        assert opened == closed and bytes(u.mem_read(a(1), a(2))) == file
        count = struct.unpack_from('>I', file, 8)[0] if file[:4] == b'ttcf' else 1
        faces += count
        put(a(4), count)
        return opened

    def create(a):
        assert [a(i) for i in range(1, 8)] == [device, 4096, 4096, 0, 0, 21, 1]
        put(a(8), texture)

    def lock(a):
        assert a(1) == texture and a(2) == 0
        put(a(3), 4096 * 4)
        put(a(3) + 4, atlas)

    def metrics(a):
        put(a(2), 16)
        put(a(2) + 4, 12)
        return 1

    def outline(a):
        assert a(2) in (32, 65, 66) and a(3) == 6
        if a(2) == 32:
            u.mem_write(a(4), struct.pack('<4i2h', 0, 0, 0, 0, 6, 0))
            return 0
        u.mem_write(a(4), struct.pack('<4i2h', 3, 2, 1, 10, 5, 0))
        if a(5):
            assert a(5) == 8
            u.mem_write(a(6), bytes([0, 32, 64, 0, 64, 32, 0, 0]))
        return 8

    for pc in (0x1002F35D, 0x1002F218, 0x10024520):
        hook(pc, allocate)
    for pc in (0x1002F427, 0x10024540, 0x10032604):
        hook(pc, lambda a: 0)
    hook(0x10033A90, fill)
    hook(0x10030198, cat)
    hook(0x101891EC, convert, 24, True)
    hook(0x10189768, op, 0, True)
    hook(0x1018972C, stat, 0, True)
    hook(0x10189760, read, 0, True)
    hook(0x1018975C, close, 0, True)
    hook(0x10189008, register, 16, True)
    hook(0x10189048, lambda a: 1, 4, True)
    hook(0x10189064, lambda a: 2, 4, True)
    hook(0x1018900C, lambda a: 3, 8, True)
    hook(0x1018905C, metrics, 8, True)
    hook(0x10189058, outline, 28, True)
    hook(0x10189030, lambda a: 1, 4, True)
    put(0x10928FE0, device)
    put(device, device + 0x100)
    put(texture, texture + 0x100)
    hook(device + 0x100 + 92, create, 36, True)
    hook(texture + 0x100 + 76, lock, 20, True)
    hook(texture + 0x100 + 80, lambda a: 0, 8, True)
    put(owner, 0x40064000)
    put(0x1250D708, 1)
    u.mem_write(probe, ' ABBA\0'.encode('utf-16le'))
    keys = {}
    requests = 0
    passes = 0

    def collect(uc, pc, size, ctx):
        nonlocal passes, requests
        sp = uc.reg_read(SP)
        assert get(sp + 4) == 1
        style = get(sp + 24) & 255
        raw = wide(get(sp + 8))
        requests += len(raw) // 2
        passes += 1
        for i in range(0, len(raw), 2):
            keys.setdefault(bytes([style]) + raw[i : i + 2], None)
        # Keep the original call count, style definitions and all lookup and
        # packing instructions, but bound raster work to a fixed mask probe.
        put(sp + 8, probe)

    u.hook_add(UC_HOOK_CODE, collect, begin=0x10027C70, end=0x10027C70)
    for pc in (0x10188030, 0x10188000, 0x10187F20, 0x100769B0):
        call(pc)
    assert opened == closed == 4 and faces == 10
    assert allocations[0] == 80 and allocations[5:17] == [
        504000,
        72000,
        1200000,
        600000,
        404,
        404,
        12000,
        504000,
        40028,
        120000,
        120000,
        8,
    ]
    assert passes == 282 and requests == 85111 and len(keys) == 27523, (passes, requests, len(keys))
    assert get(get(owner)) == 0xFFFFFF9D
    ng = get(owner + 1134 * 4) - 1
    nr = get(owner + 1137 * 4)
    glyph = get(owner + 1129 * 4)
    rect = get(owner + 1136 * 4)
    expected = [
        str(ng),
        str(nr),
        digest(u.mem_read(glyph + 40, ng * 40)),
        digest(u.mem_read(rect, nr * 20)),
        digest(u.mem_read(owner + 28, 4480)),
        digest(u.mem_read(atlas, 4096 * 4096 * 4)),
    ]
    native = subprocess.check_output(
        [args.executable, '--inspect', args.game_root], text=True, timeout=90
    ).splitlines()
    assert len(native) > 3
    host = native[0].split()
    probe_record = native[-1].split()
    assert host[0] == 'host' and probe_record[0] == 'probe'
    assert list(map(int, host[1:6])) == [opened, faces, 12040048, requests, len(keys)]
    assert host[-1] == digest(b''.join(keys)), 'Preload key order differs'
    assert probe_record[1:] == expected, (probe_record[1:], expected)
    # Keep the measured private GDI metrics identical on both sides of the
    # geometry test. The isolated code still performs lookup, spacing, layer
    # linking and vertex construction. No rendered font bytes enter the report.
    heads, links = get(owner + 1131 * 4), get(owner + 1132 * 4)
    u.mem_write(heads, bytes(10007 * 4))
    for k, row in enumerate(native[3:-1], 1):
        kind, code, *values = row.split()
        code = int(code)
        assert kind == 'metric' and 32 <= code <= 0xFFFF and len(values) == 8 and k <= 512
        bucket = heads + 4 * ((2 * 257 + code) % 10007)
        put(links + 4 * k, get(bucket))
        put(bucket, k)
        u.mem_write(glyph + k * 40, struct.pack('<BBH8iHH', 2, 1, 0, *map(int, values), code, 0))
    # 10024600 resets the draw cursor to one. CTxt supplies unclipped style 2.
    style = 0x40067000
    put(owner + 16, 0x40066000)
    put(owner + 1141 * 4, 1)
    put(0x10929070, 768)
    put(0x10929074, 1360)
    u.reg_write(CX, style)
    call(0x10026950)
    put(style + 60, 0)
    lines = [(35, 35, b'MBR:J:A:A:2019121100'), (49, 57, text(0x1026FA7C) % text(0x1026FA6C))]
    for i in range(7):
        y = 85 + i * 21
        lines.extend(
            [
                (56, y, text(get(0x103764BC + i * 4))),
                (269, y, text(0x1026FAB0)),
                (276, y, text(get(0x103764D8))),
                (339, y, b''),
            ]
        )
    for x, y, value in lines:
        u.mem_write(probe, (value.decode('cp932') + '\0').encode('utf-16le'))
        u.reg_write(CX, owner)
        call(0x10027BF0, 2, x, y, probe, 0, style, 0)
    quads = get(owner + 1141 * 4) - 1
    assert quads == 160 and get(0x40066000) == quads
    assert get(get(owner + 1138 * 4)) == 1 and get(get(owner + 1139 * 4)) == quads
    for i in range(1, quads + 1):
        assert get(get(owner + 1140 * 4) + i * 4) == (i + 1 if i < quads else 0)
        assert u.mem_read(get(owner + 12) + 24 * i, 24) == struct.pack('<6I', 0, 0, 768, 1360, 0, 0)
    fingerprint = digest(u.mem_read(get(owner + 4) + 168, quads * 168))
    assert native[1] == 'geometry ' + fingerprint, 'Boot glyph vertex or submission order mismatch'
    # The first failed check changes both text and color. Let the original
    # font instructions place the module-sourced, localized error labels.
    lines[4] = (276, 85, text(get(0x103764D8 + 3 * 4)))
    error_table = 0x10272D88
    for i, field in enumerate((0, 8, 12)):
        x = 34 + get(0x10273128 + i * 8)
        y = 581 + get(0x1027312C + i * 8)
        label = text(get(error_table + field))
        if field == 8:
            label = label % 0
        lines.append((x, y, label))
    put(owner + 1141 * 4, 1)
    for p in (get(owner + 16), get(owner + 1138 * 4), get(owner + 1139 * 4)):
        put(p, 0)
    for index, (x, y, value) in enumerate(lines):
        u.mem_write(
            style + 20, struct.pack('<4f', 1, 0, 0, 1) if index in (4, 5) else struct.pack('<4f', 1, 1, 1, 1)
        )
        u.mem_write(probe, (value.decode('cp932') + '\0').encode('utf-16le'))
        u.reg_write(CX, owner)
        call(0x10027BF0, 2, x, y, probe, 0, style, 0)
    dialog_quads = get(owner + 1141 * 4) - 1
    assert dialog_quads > quads and get(0x40066000) == dialog_quads
    dialog_hash = digest(u.mem_read(get(owner + 4) + 168, dialog_quads * 168))
    assert native[2] == f'dialog {6*dialog_quads} {dialog_hash}', (native[2], dialog_quads, dialog_hash)
    # Exercise wrap and no-fit branches independently of the small raster probe.
    rng = random.Random(0x10026170)
    inputs = []
    answers = []
    base = 0x41A00000
    for i in range(300):
        items = []
        for row in range(i % 8):
            x = 0
            while x < 4092:
                width = rng.randrange(60, 900)
                if x + width >= 4096:
                    break
                items.append((1, x, row * 480, width, rng.randrange(100, 470)))
                x += width + rng.randrange(1, 150)
        w, h = rng.randrange(1, 3900), rng.randrange(1, 4000)
        inputs.append(' '.join(map(str, [len(items), w, h, *[k for item in items for k in item[1:]]])))
        if items:
            u.mem_write(base, b''.join(struct.pack('<5i', *item) for item in items))
        put(owner + 1136 * 4, base)
        put(owner + 1137 * 4, len(items))
        u.reg_write(CX, owner)
        rc = call(0x10026170, base - 8, base - 4, w, h)
        answers.append('-1 -1' if rc else f'{get(base-8)} {get(base-4)}')
    native = subprocess.check_output(
        [args.executable, '--packing'], input='\n'.join(inputs) + '\n', text=True, timeout=15
    ).splitlines()
    assert native == answers, (
        'Atlas position mismatch',
        next((i for i, (x, y) in enumerate(zip(native, answers)) if x != y), None),
    )
    return dict(
        files=opened,
        faces=faces,
        bytes=int(host[3]),
        calls=passes,
        requests=requests,
        glyphs=len(keys),
        rectangles=int(host[6]),
        highest_row=int(host[7]),
        cache_hits=int(host[8]),
        probe_glyphs=ng,
        probe_rectangles=nr,
        probe_pixel_bytes=4096 * 4096 * 4,
        packing_cases=len(answers),
        boot_vertices=6 * quads,
        boot_vertex_bytes=168 * quads,
        dialog_vertices=6 * dialog_quads,
        dialog_vertex_bytes=168 * dialog_quads,
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'executable', 'dependencies', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    args.game_root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to(args.game_root / k) for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    raw = (args.game_root / 'modules/reflecbeat.dll').read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    counts = compare(args, raw)
    report = dict(
        status='passed',
        game_sha256=GAME,
        **counts,
        limits='Isolated preload order, lookup and boot label geometry with common GDI metrics. Source texture, device, conversion and AVS calls are fixtures. Atlas comparison uses fixed masks, not CoreText versus GDI pixel parity.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original font manager, private files, glyph keys and atlas', counts)


if __name__ == '__main__':
    main()

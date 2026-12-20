"""Read-only resident dispatch and handle oracle. No OS loader, graphics API or server calls."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from verify_original_bm2d import hashes


def compare(root, rows, bitmap):
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX as AX, UC_X86_REG_EBX as BX, UC_X86_REG_ECX as CX
    from unicorn.x86_const import UC_X86_REG_EDI as DI, UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP
    from unicorn.x86_const import UC_X86_REG_EDX as DX
    import pefile

    stack, end = 0x40010000, 0x40020000

    class Image:
        def __init__(self, name):
            raw = (root / 'modules' / name).read_bytes()
            assert hashlib.sha256(raw).hexdigest() == hashes[name]
            pe = pefile.PE(data=raw)
            data = pe.get_memory_mapped_image()
            assert pe.OPTIONAL_HEADER.ImageBase == 0x10000000
            self.u = u = Uc(UC_ARCH_X86, UC_MODE_32)
            u.mem_map(0, 4096)
            u.mem_map(0x10000000, (len(data) + 4095) & ~4095)
            u.mem_write(0x10000000, data)
            u.mem_map(0x40000000, 0x400000)
            self.next = 0x40100000
            self.sizes = {}

        def put(self, p, n):
            self.u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

        def get(self, p):
            return struct.unpack('<I', self.u.mem_read(p, 4))[0]

        def text(self, p):
            return bytes(self.u.mem_read(p, 256)).split(b'\0')[0]

        def alloc(self, n, old=0):
            assert 0 < n < 65536
            p = self.next
            self.next += (n + 15) & ~15
            self.sizes[p] = n
            if old:
                self.u.mem_write(p, bytes(self.u.mem_read(old, min(n, self.sizes[old]))))
            return p

        def hook(self, address, callback):
            def invoke(u, pc, size, ctx):
                sp = u.reg_read(SP)
                value = callback(lambda i: self.get(sp + 4 * i))
                u.reg_write(AX, value & 0xFFFFFFFF)
                u.reg_write(IP, self.get(sp))
                u.reg_write(SP, sp + 4)

            self.u.hook_add(UC_HOOK_CODE, invoke, begin=address, end=address)

        def indirect(self, iat, callback):
            address = self.alloc(16)
            self.put(iat, address)
            self.hook(address, callback)

        def call(self, pc, *args):
            self.u.reg_write(SP, stack)
            for i, n in enumerate((end, *args)):
                self.put(stack + i * 4, n)
            self.u.emu_start(pc, end, count=200000)
            assert self.u.reg_read(IP) == end, hex(pc)
            return self.u.reg_read(AX)

    game = Image('reflecbeat.dll')
    game.hook(0x1002F35D, lambda a: game.alloc(a(1)))
    owner = game.call(0x1005FB50)
    sentinel = game.get(owner + 20)
    assert list(game.sizes.values()) == [32, 4, 12]
    assert game.get(0x12479024) == owner and game.get(game.get(owner)) == owner
    assert game.get(sentinel) == game.get(sentinel + 4) == sentinel
    assert game.get(owner + 24) == game.get(owner + 28) == 0

    def format_path(a):
        fmt = game.text(a(3))
        if fmt == b'/data/graphics_rb6/%s':
            result = fmt % game.text(a(4))
        elif fmt == b'%s%s':
            result = game.text(a(4)) + game.text(a(5))
        else:
            assert fmt == b'/afp%d%s'
            result = fmt % (a(4), game.text(a(5)))
        assert len(result) < a(2)
        game.u.mem_write(a(1), result + b'\0')
        return len(result)

    game.indirect(0x10189730, format_path)
    game.hook(0x10001040, format_path)

    def worker(a):
        index = game.u.reg_read(DI)
        path = game.text(game.u.reg_read(AX))
        assert path == b'/data/graphics_rb6/' + game.text(game.get(0x103647F0 + 16 * index))
        seen.append((index, a(1)))
        return 0 if index == fail else 1

    game.hook(0x10179B40, worker)
    schedule = [tuple(row[:2]) for row in rows]
    assert [r[0] for r in schedule] == [0, 6, 9, 12, 63, 1]
    for fail in [None, *[row[0] for row in rows]]:
        seen = []
        game.put(0x1037055C, 0)
        game.put(0x10370560, 3)
        game.put(0x10370564, 4)
        expected = []
        for group in [0, 2]:
            game.u.reg_write(BX, group)
            ok = game.call(0x100B2B50) & 255
            candidates = [x for x in schedule if x[1] == group]
            for item in candidates:
                expected.append(item)
                if item[0] == fail:
                    break
            assert ok == int((fail, group) not in candidates)
        assert seen == expected
        assert [game.get(0x1037055C + 4 * i) for i in range(3)] == ([0, 3, 4] if fail is None else [1, 0, 0])

    # Run 1002B910 with the mounted-file and AFPU boundaries isolated. Verify
    # the record contents and the two distinct negative exits, including which
    # exit keeps its mount. Do not replace failure with success in the app.
    game.put(0x10378468, 0x1028C702)
    assert not game.text(0x1028C702)

    def copy(a):
        game.u.mem_write(a(1), bytes(game.u.mem_read(a(2), a(3))))
        return a(1)

    game.hook(0x10033C30, copy)
    game.hook(0x1002DB00, lambda a: 0)

    def mount(a):
        assert game.text(a(1)) == target and game.text(a(2)) == path
        assert game.text(a(3)) == b'imagefs' and not a(4)
        calls.append('mount')
        return -1 if branch == 1 else 12

    def ngp(a):
        assert game.text(a(1)) == path and game.text(a(2)) == target
        calls.append('ngp')
        return -8 if branch == 2 else package

    game.indirect(0x10189778, mount)
    game.indirect(0x101894DC, ngp)
    game.indirect(0x101894D8, lambda a: calls.append(('streams', a(1))) or 0)
    game.indirect(0x10189634, lambda a: calls.append(('unmount', game.text(a(1)))) or 0)
    for slot, (index, group, package, *_) in enumerate(rows):
        path = b'/data/graphics_rb6/' + game.text(game.get(0x103647F0 + 16 * index))
        target = b'/afp%d%s' % (slot, path)
        src = game.alloc(256)
        game.u.mem_write(src, path + b'\0')
        for branch in range(3):
            record = game.alloc(792)
            game.put(record + 4, 16)
            game.u.reg_write(CX, record)
            game.call(0x1002B8B0)
            calls = []
            game.u.reg_write(CX, record)
            assert game.call(0x1002B910, slot, src, group) & 255 == int(not branch)
            assert [game.text(record + off) for off in (8, 264, 520)] == [path, path, target]
            assert game.get(record) == slot and game.get(record + 780) == 1
            assert game.get(record + 4) == (16 if branch else group)
            assert game.get(record + 784) == (1 if branch else 2)
            assert game.get(record + 788) == (package, 0, 0xFFFFFFF8)[branch]
            assert calls == ['mount', 'ngp', ('streams', package), ('unmount', target)][: (4, 1, 2)[branch]]
            if not branch:
                game.u.reg_write(CX, record)
                assert game.call(0x1002B910, -1, src, 16) & 255 == 1
                assert game.get(record + 780) == 2 and len(calls) == 4

    avs = Image('libavs-win32.dll')
    src, out = avs.alloc(256), avs.alloc(256)
    samples = [
        (b'/1/_x $+-.:@~', b'/_1/__x_A_B_C_D_E_F_G_H'),
        (b'/3_a-b.xml', b'/_3__a_Db_Exml'),
        (b'/tex/texturelist.xml', b'/tex/texturelist_Exml'),
        (b'/afp/bsi/91ab', b'/afp/bsi/_91ab'),
    ]
    for name, encoded in samples:
        avs.u.mem_write(src, name + b'\0')
        assert avs.call(0x100239F0, 0, 0, src, out, 256) == 0 and avs.text(out) == encoded
        assert avs.call(0x100239F0, 0, 0, src, out, len(encoded)) == 0x80070024
    avs.hook(0x10022940, lambda a: 0)
    avs.hook(0x100228B0, lambda a: 0)
    f = avs.alloc(300) + 16
    avs.put(f - 12, avs.alloc(632))
    avs.put(f + 8, 7)
    avs.put(f + 12, -7)
    assert avs.call(0x10023620, f, out) == 1
    assert struct.unpack('<qqqIQHH', avs.u.mem_read(out, 40)) == (-7, -7, -7, 1, 7, 2, 0o444)
    seeks = [(-3, 2, 4), (-5, 1, 0x80070016), (0, 1, 4), (90, 0, 90), (0x100000003, 0, 3)]
    for offset, origin, result in seeks:
        assert avs.call(0x100237D0, f, offset, offset >> 32, origin) == result

    # Exercise the real AFPU generation counter, package lookup, sheet, image,
    # movie and GE2D entry points. Heap copies and log/graphics services are
    # isolated; no host DLL entry point runs and no original media is emitted.
    util = Image('libafputils-win32.dll')
    util.hook(0x10011AA0, lambda a: util.alloc(a(2), a(1)))
    util.hook(0x10011CA0, lambda a: util.alloc(a(1)))
    util.hook(0x10011B90, lambda a: a(1))

    def fill(a):
        assert a(3) <= 72
        util.u.mem_write(a(1), bytes([a(2)]) * a(3))
        return a(1)

    util.indirect(0x1001E208, fill)
    util.indirect(0x1001E1F0, lambda a: int(util.text(a(1)) != util.text(a(2))))
    assert util.get(util.call(0x10003490)) == 0x30000000
    afp = Image('libafp-win32.dll')
    table = afp.alloc(8192)
    afp.put(0x101068B4, table)
    afp.put(0x101068A4, 2048 << 16)
    for slot in range(2048):
        afp.put(table + slot * 4, afp.alloc(20))
    streams = 0
    for index, group, package, sheet, images, movies, *pairs in rows:
        p = util.call(0x10003490)
        assert util.get(p) == package
        assert util.get(util.call(0x10005960, package, 1)) == sheet
        assert util.call(0x10005D40, package, images)
        assert util.get(p + 8) == 1 + (images << 16)
        if index == 0:
            # Bind just the source UV row for the USB panel. The real AFPU
            # name search, handle checks and half-texel conversion still run.
            at, width, height, *fields = bitmap
            assert 0 <= at < images
            key = util.alloc(128)
            util.u.mem_write(key, game.text(0x10272D5C) + b'\0')
            other = util.alloc(128)
            util.u.mem_write(other, b'unrelated\0')
            image_rows = util.get(p + 32)
            for k in range(images):
                util.put(image_rows + 20 * k + 16, other)
            entry = image_rows + 20 * at
            util.put(entry + 16, key)
            util.put(entry + 4, sheet)
            util.u.mem_write(entry + 8, struct.pack('<4H', *fields[:4]))
            tex = util.get(p + 28)
            util.put(tex + 4, sheet)
            util.put(tex + 8, width)
            util.put(tex + 12, height)
            output = util.alloc(48)
            util.u.reg_write(AX, output)
            util.u.reg_write(DX, key)
            assert util.call(0x10006128) == 0
            info = struct.unpack('<12I', util.u.mem_read(output, 48))
            assert info[1:5] == (sheet, sheet, width, height) and info[-1] == key
            assert list(info[:2] + info[5:11]) == fields[4:], (info, fields)
        assert len(pairs) == movies * 2
        shapes = 0
        for count, stream in zip(pairs[::2], pairs[1::2], strict=True):
            assert util.call(0x10008930, package, 0x40100000, 0, 93, 0x40100010) > 0
            for _ in range(count):
                assert util.call(0x10008150, package, 0, 0, 0x40100020) > 0
            shapes += count
            movie = afp.alloc(96)
            afp.put(movie, 0x41503208)
            assert afp.call(0x10001AE0, movie, 93) == stream
            assert afp.call(0x10002C00, stream, movie + 16) == 0
            slot = afp.get(table + streams * 4)
            assert [afp.get(slot + k) for k in (4, 8, 16)] == [stream, movie, movie + 16]
            streams += 1
        assert util.get(p + 16) == shapes + (movies << 16)
    return dict(
        dispatch_cases=7,
        resource_cases=24,
        list_allocations=3,
        path_cases=2 * len(samples),
        seek_cases=len(seeks),
        stat_cases=1,
        packages=len(rows),
        boot_sprite_fields=8,
        streams=streams,
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((root / k).resolve()) for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    for name, digest in hashes.items():
        assert hashlib.sha256((root / 'modules' / name).read_bytes()).hexdigest() == digest
    native = subprocess.check_output([args.executable, '--inspect', root], text=True, timeout=60).splitlines()
    assert len(native) == 8 and native[0].startswith('bitmap ') and native[-1].startswith('totals ')
    rows = [list(map(int, line.split()[1:])) for line in native[:-1] if line.startswith('row ')]
    counts = compare(root, rows, list(map(int, native[0].split()[1:])))
    members, images, geometry, frames, sheet_bytes, used = map(int, native[-1].split()[1:])
    assert (members, images, geometry, frames, sheet_bytes) == (482, 241, 191, 1882, 22020096)
    counts.update(
        members=members,
        images=images,
        geometry=geometry,
        root_frames=frames,
        sheet_bytes=sheet_bytes,
        native_utility_used=used,
    )
    report = dict(
        status='passed',
        hashes=hashes,
        **counts,
        limits='Native read-only AVS task loads and all member bytes compared with the independent archive reader. Original instructions for list startup, dispatch, resource record branches, imagefs path/stat/seek and AFPU/AFP handles. Cold counts feed isolated entry calls; allocation, string formatting, task, mount and rendering boundaries are intercepted. No full Windows process, global script execution, audio, network or device comparison.'
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS resident dispatch and handle comparisons', counts)


if __name__ == '__main__':
    main()

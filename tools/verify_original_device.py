"""Compare the original cold USB failure and game worker, without Windows I/O or a live driver."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

HASHES = {
    'reflecbeat.dll': 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8',
    'device.dll': '5ddcd6ef947ff58bf2e242ae9de4b8d0c4918811d997accade911cf05101237c',
}


def compare(args):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX as AX, UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP

    class Image:
        def __init__(self, name):
            raw = (args.game_root / 'modules' / name).read_bytes()
            if hashlib.sha256(raw).hexdigest() != HASHES[name]:
                raise ValueError('Wrong ' + name + ' revision')
            pe = pefile.PE(data=raw)
            image = pe.get_memory_mapped_image()
            assert pe.OPTIONAL_HEADER.ImageBase == 0x10000000
            self.u = u = Uc(UC_ARCH_X86, UC_MODE_32)
            u.mem_map(0, 4096)
            u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
            u.mem_write(0x10000000, image)
            u.mem_map(0x50000000, 0x80000)
            self.imports = {
                (m.dll.lower(), s.name or s.ordinal): s.address
                for m in pe.DIRECTORY_ENTRY_IMPORT
                for s in m.imports
            }
            self.stub = 0x50040010

        def get(self, p):
            return struct.unpack('<I', self.u.mem_read(p, 4))[0]

        def put(self, p, n):
            self.u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

        def text(self, p):
            return bytes(self.u.mem_read(p, 128)).split(b'\0', 1)[0]

        def hook(self, address, fn, pop=0):
            def execute(u, pc, size, ctx):
                sp = u.reg_read(SP)
                value = fn(lambda n: self.get(sp + 4 * n))
                u.reg_write(AX, (value or 0) & 0xFFFFFFFF)
                u.reg_write(SP, sp + 4 + pop)
                u.reg_write(IP, self.get(sp))

            self.u.hook_add(UC_HOOK_CODE, execute, begin=address, end=address)

        def bind(self, key, fn, pop=0, module=b'libavs-win32.dll'):
            self.put(self.imports[module, key], self.stub)
            self.hook(self.stub, fn, pop)
            self.stub += 16

        def call(self, address, *values):
            stack, end = 0x50030000, 0x50040000
            self.u.reg_write(SP, stack)
            for i, value in enumerate((end, *values)):
                self.put(stack + 4 * i, value)
            try:
                self.u.emu_start(address, end, count=150000)
            except Exception as e:
                raise RuntimeError('Device instructions stopped at ' + hex(self.u.reg_read(IP))) from e
            assert self.u.reg_read(IP) == end
            return struct.unpack('<i', struct.pack('<I', self.u.reg_read(AX)))[0]

    # No working device is provided. Both SetupAPI calls fail before opening a
    # physical endpoint. Retain the DLL's own initialization and error path.
    device = Image('device.dll')
    cleared = []
    opens = []
    logs = []

    def fill(a):
        assert a(2) == 0 and a(3) in (24, 280, 1144, 2048)
        cleared.append((a(1), a(3)))
        device.u.mem_write(a(1), bytes(a(3)))
        return a(1)

    def setup(a):
        assert a(1) and not a(2) and not a(3) and a(4) == 0x12
        opens.append(a(1))
        return -1

    def version(a):
        assert device.text(a(1)) == b'/env/avs2/version' and a(3) == 32
        device.u.mem_write(a(2), b'2.15.8\0')
        return 7

    def copy(a):
        value = device.text(a(2))
        assert len(value) < a(3) <= 512
        device.u.mem_write(a(1), value + b'\0')
        return a(1)

    device.bind(232, fill)
    device.bind(216, copy)
    device.bind(207, version)
    for ordinal in (356, 357, 358):
        device.bind(ordinal, lambda a: logs.append(device.text(a(1))))
    device.bind(b'SetupDiGetClassDevsW', setup, 16, b'setupapi.dll')
    device.u.mem_write(0x1000E718, b'\xaa' * (280 + 1144))
    rc = device.call(0x100012A0, 600)
    assert rc == -1 and len(opens) == 2 and opens[0] == opens[1]
    assert [n for _, n in cleared] == [280, 1144, 24, 2048, 2048]
    assert not any(device.u.mem_read(0x1000E718, 280 + 1144))
    assert logs[-1] == b'device'

    game = Image('reflecbeat.dll')
    game.put(0x50051000, 0x50051100)
    game.u.mem_write(0x50051100, b'fs\0')

    def mount(a):
        assert [game.text(a(i)) for i in (1, 2, 3)] == [b'/factory', b'g:/', b'fs'] and not a(4)
        history.append('mount')
        return 32 if mode else -1

    def unmount(a):
        assert game.text(a(1)) == b'/factory'
        history.append('unmount')

    def open_file(a):
        assert game.text(a(1)) == b'/factory/rbfact00.txt' and (a(2), a(3)) == (1, 0o644)
        history.append('open')
        return 67 if mode >= 2 else -1

    def copy_path(a):
        assert a(2) == 512 and game.text(a(3)) == b'/factory/rbfact00.txt'
        game.u.mem_write(a(1), game.text(a(3)) + b'\0')

    def stat(a):
        assert a(1) == 67
        game.put(a(2) + 28, len(marker))
        return 1

    def read(a):
        assert a(1) == 67 and a(3) == len(marker)
        if marker:
            game.u.mem_write(a(2), marker)
        history.append('read')
        return len(marker)

    def initialize(a):
        assert a(1) == 600
        history.append('usb')
        return rc

    def sleep(a):
        assert a(1) == 16 and not a(2)
        waits.append((game.get(0x1247902C), game.get(0x12497AFC), game.get(0x12497B00)))

    def task(a):
        assert tuple(a(i) for i in range(1, 5)) == (0x1005C5E0, 0, 4096, 3)
        assert game.u.mem_read(0x12477D73, 1) == b'\1'
        return 81

    game.bind(2, lambda a: 0x50051000)
    game.bind(55, mount)
    game.bind(56, unmount)
    game.bind(58, open_file)
    game.bind(78, stat)
    game.bind(61, read)
    game.bind(65, lambda a: history.append('close'))
    game.bind(6, task)
    game.bind(9, sleep)
    game.bind(13, lambda a: joins.append(('join', a(1), a(2))))
    game.bind(8, lambda a: joins.append(('destroy', a(1))))
    game.bind(b'device_initialize', initialize, module=b'device.dll')
    game.hook(0x100307FE, copy_path)
    game.hook(0x1002F6DC, lambda a: 0x50053000)
    for target in (0x1002F2A9, 0x1002F427):
        game.hook(target, lambda a: 0)
    expected = []
    for mode in range(4):
        marker = b'test marker' if mode == 2 else b''
        history, waits, joins = [], [], []
        game.u.mem_write(0x12479028, bytes(12))
        game.u.mem_write(0x12477DC1, bytes(18))
        game.u.mem_write(0x102AEB94, b'\1')
        game.call(0x100B25D0)
        assert game.call(0x1005CD40) & 255 == 1
        game.call(0x1005C230)
        assert not joins and game.get(0x12479028) == 81
        assert game.call(0x1005C5E0) == 0
        assert waits == [(1, 0, 0), (3, 2, 0), (26, 3, 3)]
        assert history == ['mount'] + (
            ['open'] + (['read', 'close'] if mode >= 2 else []) + ['unmount'] if mode else []
        ) + ['usb']
        game.call(0x1005C230)
        assert joins == [('join', 81, 0), ('destroy', 81)] and not game.get(0x12479028)
        assert game.u.mem_read(0x102AEB94, 1) == b'\0' and game.u.mem_read(0x12477DC2, 1) == b'\1'
        expected.append(
            [
                mode,
                game.u.mem_read(0x12477DD1, 1)[0],
                int('unmount' in history),
                600,
                len(opens),
                rc,
                *waits[-1],
                game.u.mem_read(0x12477DC1, 1)[0],
                len(waits),
            ]
        )
    rows = subprocess.check_output([args.executable, '--inspect'], text=True, timeout=20).splitlines()
    actual = [list(map(int, row.split())) for row in rows]
    assert actual == expected, (actual, expected)
    return dict(
        worker_cases=len(expected),
        driver_opens=len(opens),
        device_result=rc,
        clear_sizes=[n for _, n in cleared],
        delay_transitions=3 * len(expected),
        joined=len(expected),
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    args.game_root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to(args.game_root / x) for x in ('modules', 'data', 'dev', 'prop')
    ):
        raise ValueError('Use a fresh report outside the original inputs')
    sys.path.insert(0, str(args.dependencies.resolve()))
    counts = compare(args)
    with args.report.open('x', encoding='utf8') as out:
        json.dump(
            dict(
                status='passed',
                hashes=HASHES,
                **counts,
                limits='Original instructions with isolated AVS file, task and timer boundaries, unavailable SetupAPI and no physical endpoints. Native tests use generated folders only.'
            ),
            out,
            indent=2,
        )
        out.write('\n')
    print('PASS device worker and USB error path', counts)


if __name__ == '__main__':
    main()

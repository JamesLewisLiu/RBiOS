"""Compare the original game-data allocations, records and first ten initializers in isolated memory."""

import argparse
import hashlib
import io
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
        UC_X86_REG_EDX,
        UC_X86_REG_EIP,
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

    alloc = 0x61000000
    u.mem_map(alloc, 0x1000000)
    targets = {
        0x1002F35D: 'new',
        0x1002F218: 'array',
        0x1002F427: 'delete-array',
        0x10033A90: 'memset',
        0x10090DE3: 'built',
        0x10090DEE: 'dispatch',
        0x10095240: 'cabinet',
    }
    for idx, (iat, name) in enumerate(
        [
            (0x10189708, 'time'),
            (0x10189714, 'padded'),
            (0x10189720, 'string'),
            (0x10189528, 'facility'),
            (0x101896F8, 'copy'),
        ]
    ):
        ptr = imports + idx * 16
        put(iat, ptr)
        targets[ptr] = name

    def hook(uc, addr, size, unused):
        nonlocal cursor
        sp = uc.reg_read(UC_X86_REG_ESP)
        arg = lambda i: get(sp + i * 4)
        op = targets[addr]
        res = 0
        if op in ('new', 'array'):
            n = arg(1)
            assert 0 < n <= 0x400000
            res = cursor
            cursor += (n + 31) & ~15
            assert cursor <= alloc + 0x1000000
            blocks.append((res, n))
        elif op == 'delete-array':
            assert arg(1) == 0
        elif op == 'memset':
            res = arg(1)
            n = arg(3)
            assert n <= 0x400000
            uc.mem_write(res, bytes([arg(2) & 255]) * n)
        elif op == 'time':
            assert arg(1) == 1
            ms = start + len(ticks) * 1003
            ticks.append(ms)
            res = ms & 0xFFFFFFFF
            uc.reg_write(UC_X86_REG_EDX, ms >> 32)
        elif op in ('padded', 'string'):
            n = arg(3)
            assert n <= 33
            text = bytes(uc.mem_read(arg(2), n)).split(b'\0', 1)[0]
            assert len(text) < n
            uc.mem_write(arg(1), text.ljust(n, b'\0') if op == 'padded' else text + b'\0')
            res = arg(1) if op == 'padded' else len(text)
        elif op == 'copy':
            assert arg(3) == 16
            res = arg(1)
            uc.mem_write(res, bytes(uc.mem_read(arg(2), 16)))
        elif op == 'facility':
            assert arg(1) == 4 and bytes(uc.mem_read(arg(2), 12)) == b'location/id\0' and arg(4) == 9
            facility.append(4)
            res = 0xFFFFFFFF
        elif op == 'built':
            owners.extend(words(0x10A71050, 33))
            assert len(set(owners)) == 33
            assert len(ticks) == 6 and len(blocks) == 50
            compare_snapshot(0)
            return
        elif op == 'dispatch':
            assert owner_index(uc.reg_read(UC_X86_REG_ECX)) == len(dispatched)
            dispatched.append(uc.reg_read(UC_X86_REG_EAX))
            return
        elif op == 'cabinet':
            uc.emu_stop()
            return
        else:
            raise AssertionError(op)
        uc.reg_write(UC_X86_REG_EAX, res)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)

    def owner_index(ptr):
        return owners.index(ptr)

    for address in targets:
        u.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)
    # Verify class identity before masking any virtual table slots. All native
    # pointers are out-of-line. Compare each target allocation AND its offset.
    names = (
        'Common EventPhase StageResult PlayerAccount PlayerItem PlayerItemAnnounce PlayerInfo PlayerConfig '
        'MusicInfo MusicRecord CabinetSetting CabinetPlayLog HitChart ShopScoreRanking ShopDailyRanking '
        'ItemShop ClassCheck PlayerParam PlayerEpisode Continue TopRanker RivalScore LoginBonus PlayerMylist '
        'ShareBox RivalRanking PlayerMusicRankPoint JustCollection PlayerCharaCard PlayerQuest '
        'PlayerPickUpFriend PlayerGhost PlayerGeneralEvent'
    ).split()

    def take():
        return struct.unpack('<I', native.read(4))[0]

    def compare_snapshot(completed):
        assert take() == len(blocks) and take() == completed
        for owner, name in zip(owners, names, strict=True):
            assert blocks[take()][0] == owner
            table = get(owner)
            type_name = get(get(table - 4) + 12) + 8
            assert bytes(u.mem_read(type_name, 96)).split(b'\0')[0] == f'.?AVC{name}GameData@@'.encode()
        assert [take() for _ in range(16)] == words(0x12477E20, 16)
        refs = 0
        for i, (ptr, n) in enumerate(blocks):
            original = u.mem_read(ptr, n)
            assert take() == n

            def strip(offset, expected):
                assert get(ptr + offset) == expected, (i, offset, expected)
                original[offset : offset + 4] = b'\0' * 4

            if ptr in owners:
                strip(0, get(ptr))
            if ptr == owners[2]:
                for stage in range(6):
                    for ghost in range(3):
                        strip(4 + stage * 1780 + 56 + ghost * 76, 0x10293810)
            if ptr == owners[16]:
                for slot in range(15):
                    strip(60 + slot * 36, 0x10293120)
            for _ in range(take()):
                offset = take()
                target, capacity = blocks[take()]
                within = take()
                assert within < capacity
                strip(offset, target + within)
                refs += 1
            actual = native.read(n)
            if original != actual:
                diff = [
                    (offset, old, new)
                    for offset, (old, new) in enumerate(zip(original, actual))
                    if old != new
                ]
                raise AssertionError(
                    f'Region {region}, reset count {completed}, allocation {i}, {len(diff)} mismatches, first offsets {[i[0] for i in diff[:12]]}'
                )
        assert refs == (36 if not completed else 66)

    cases = 0
    for region in range(4):
        for start in (1234999, 0xFFFFFFFF * 1000 - 501):
            native = io.BytesIO(
                subprocess.check_output(
                    [
                        str(args.executable),
                        '--compare',
                        str(args.game_root / 'modules/reflecbeat.dll'),
                        str(region),
                        str(start),
                    ],
                    timeout=60,
                )
            )
            cursor = alloc
            ticks = []
            blocks = []
            owners = []
            dispatched = []
            facility = []
            # The reference allocator and the native backing storage both start
            # zeroed. Do not infer uninitialized Windows heap padding from a match.
            u.mem_write(alloc, bytes(0x800000))
            u.mem_write(0x12477E20, bytes(64))
            u.mem_write(0x10A71050, bytes(132))
            put(0, 0)
            put(stack, end)
            put(0x12478FF0, region)
            u.reg_write(UC_X86_REG_ESP, stack)
            u.emu_start(0x100907A0, end, count=15000000)
            assert u.reg_read(UC_X86_REG_EIP) == 0x10095240
            assert len(blocks) == 80 and sum(n for _, n in blocks) == 7689512 and len(ticks) == 12
            assert facility == [4] and dispatched == [get(get(ptr)) for ptr in owners[:11]]
            compare_snapshot(10)
            charts = take()
            assert not native.read(1)
            assert charts == sum(get(owners[9] + 144 + 148 * n) == 2 for n in range(3780))
            cases += 1
    counts = dict(
        cases=cases,
        owners=len(owners),
        allocations=len(blocks),
        bytes=sum(n for _, n in blocks),
        initializers=10,
        chart_slots=3780,
        initial_state_two=charts,
    )
    report = dict(
        status='passed',
        dll_sha256=digest,
        **counts,
        limits='Zeroed isolated heap, synthetic AVS clocks, string and memory operations, no facility response. Stops at the cabinet settings callback. No cabinet file reads, login, remote service or scene execution.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original game data comparisons', counts)


if __name__ == '__main__':
    main()

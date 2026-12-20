"""Read-only CSnd9Library instruction and PCM comparisons for MBR 2019121100."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
PREFIX = b'/data/sound/sys_sd_rb6/'


def digest(b):
    return hashlib.md5(b, usedforsecurity=False).hexdigest()


def number(data, p):
    return struct.unpack_from('<I', data, p)[0]


def signed(x):
    return x - 0x100000000 if x >= 0x80000000 else x


def bits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def native_snapshot(args):
    raw = subprocess.check_output(
        [args.executable, '--inspect', args.game_root], text=True, timeout=120
    ).splitlines()
    init, loaded, reset = raw[:3]
    clips = {}
    controls = []
    music = []
    for row in raw[3:]:
        key, *data = row.split()
        if key == 'music':
            music.append(int(data[0]))
        elif key == 'control':
            controls.append(tuple(map(int, data)))
        else:
            clips[int(key)] = (*map(int, data[:-1]), data[-1])
    assert len(clips) == 244 and len(controls) == 60 and music == [28]
    return (init, loaded, reset), clips, controls, music[0]


def validate_audio(image, bank, clips):
    from imageio_ffmpeg import get_ffmpeg_exe

    ffmpeg = get_ffmpeg_exe()
    paths = {}
    for key in range(234 * 80):
        i, v = divmod(key, 80)
        ptr = number(image, 0x1907FC + 4 * (81 * i + v)) - 0x10000000
        name = image[ptr : image.index(0, ptr, ptr + 64)]
        if not name:
            continue
        assert name.replace(b'_', b'').isalnum()
        path = bank / (name.decode('ascii') + '.sd9')
        assert not path.is_symlink() and path.resolve().parent == bank
        paths[key] = path
    assert paths.keys() == clips.keys()

    def check(key):
        b = paths[key].read_bytes()
        slot = key // 80
        assert (
            b[:4] == b'SD9\0'
            and len(b) == number(b, 4) + number(b, 8)
            and struct.unpack_from('<H', b, 30)[0] == slot
        )
        wave = b[number(b, 4) :]
        pcm = subprocess.run(
            [
                ffmpeg,
                '-v',
                'error',
                '-f',
                'wav',
                '-i',
                'pipe:0',
                '-f',
                's16le',
                '-acodec',
                'pcm_s16le',
                'pipe:1',
            ],
            input=wave,
            capture_output=True,
            check=True,
            timeout=20,
        ).stdout
        frames, copies, group, db, checksum = clips[key]
        assert len(pcm) == 4 * frames and digest(pcm) == checksum, (
            'PCM mismatch at row',
            key,
            len(pcm),
            frames,
        )
        assert group == struct.unpack_from('<h', b, 14)[0]
        return len(pcm)

    with ThreadPoolExecutor(max_workers=3) as pool:
        return sum(pool.map(check, clips))


def compare(image, bank, snapshot, clips, controls):
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EIP as IP,
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ESI as SI,
        UC_X86_REG_FPCW,
    )

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(image) + 4095) & ~4095)
    u.mem_write(0x10000000, image)
    u.mem_map(0x40000000, 0x3000000)
    stack = 0x40040000
    end = 0x40050000
    top = 0x40100000
    stub = end + 16
    device = 0x40060000
    buffer = device + 0x1000
    fmt = buffer + 0x1000
    input_buffer = 0x41000000
    decoder = 0x41800000
    output_buffer = 0x42000000

    def get(p):
        return number(u.mem_read(p, 4), 0)

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def text(p):
        return bytes(u.mem_read(p, 256)).split(b'\0', 1)[0]

    def call(pc, *args):
        u.reg_write(SP, stack)
        u.reg_write(UC_X86_REG_FPCW, 0x27F)
        for i, n in enumerate((end, *args)):
            put(stack + i * 4, n)
        try:
            u.emu_start(pc, end, count=7000000)
        except Exception as e:
            raise RuntimeError('Isolated sound call stopped at ' + hex(u.reg_read(IP))) from e
        assert u.reg_read(IP) == end, hex(u.reg_read(IP))
        return u.reg_read(AX)

    def hook(address, fn, pop=0, indirect=False):
        nonlocal stub
        if indirect:
            put(address, stub)
            address = stub
            stub += 16

        def intercept(uc, pc, size, ctx):
            sp = uc.reg_read(SP)
            ret = get(sp)
            arg = lambda i: get(sp + 4 * i)
            v = fn(arg)
            uc.reg_write(AX, (v or 0) & 0xFFFFFFFF)
            uc.reg_write(IP, ret)
            uc.reg_write(SP, sp + 4 + pop)

        u.hook_add(UC_HOOK_CODE, intercept, begin=address, end=address)

    def observe(address, fn):
        u.hook_add(UC_HOOK_CODE, lambda *unused: fn(), begin=address, end=address)

    # DirectSound calls terminate in memory. Verify both channel masks, buffer
    # sizes, duplicate counts, rewinds and volume values from the callers.
    put(device, device + 0x100)
    put(buffer, buffer + 0x100)
    put(0x1250D708, 1)
    u.mem_write(fmt, struct.pack('<HHIIHHH', 1, 2, 44100, 176400, 4, 16, 0))
    counts = Counter()
    volumes = []
    pairs = []
    seen = []
    initialized = []
    events = []
    last = b''
    opened = b''
    decoded = 0
    expected = 0
    current = -1

    def alloc(a):
        nonlocal top
        size = a(1)
        p = top
        top += (size + 15) & ~15
        assert top < input_buffer
        counts[('alloc', size)] += 1
        return p

    def array(a):
        if a(0) == 0x100525F4:
            assert a(1) == 0x800000
            counts['extra'] += 1
            return 0x42800000
        if a(1) == 0x800000:
            return decoder
        if a(0) == 0x10052FB9:
            assert a(1) == len(opened)
            return input_buffer
        assert a(1) <= 20
        return alloc(a)

    def fill(a):
        assert a(3) <= 0xA00000
        u.mem_write(a(1), bytes([a(2) & 255]) * a(3))
        return a(1)

    def copy(a):
        assert a(3) <= 0x800000
        if a(1) != output_buffer:
            u.mem_write(a(1), bytes(u.mem_read(a(2), a(3))))
        return a(1)

    def string(a, append):
        value = (text(a(1)) if append else b'') + text(a(3))
        assert len(value) < a(2)
        u.mem_write(a(1), value + b'\0')
        return 0

    def task(a):
        assert [a(i) for i in range(1, 5)] == [0x1006BEB0, 0x12474368, 4096, 2]
        counts['task'] += 1
        return 0x40004

    def open_file(a):
        nonlocal opened, last, current, expected
        last = text(a(1))
        assert last.startswith(PREFIX) and a(2) == 1 and a(3) == 420
        leaf = last[len(PREFIX) :].decode('ascii')
        path = bank / leaf
        assert not path.is_symlink() and path.resolve().parent == bank
        opened = path.read_bytes()
        if leaf.endswith('.sd9'):
            current = struct.unpack_from('<H', opened, 30)[0]
            seen.append(current)
            if opened[13] == 51:
                expected = number(opened, 72)
            else:
                # CMusic2DXACM obtains its capacity from the complete data
                # chunk and block size, not the RIFF fact frame field.
                expected = number(opened, 118) // 256 * 244 * 4
        return 101

    def read_file(a):
        assert a(1) == 101
        b = opened[: a(3)]
        if last.endswith(b'.ssh'):
            assert a(3) == 0x1FEE0 and len(b) == 128072
            counts['ssh'] += 1
        u.mem_write(a(2), b)
        return len(b)

    def seek(a):
        assert a(1) == 101 and not a(2) and not a(3)
        return 0

    def acm(a):
        nonlocal decoded
        p = u.reg_read(SI)
        assert get(p + 180) == input_buffer + 32 and get(p + 176) == len(opened) - 32
        decoded = expected
        put(p + 12, fmt)
        put(p + 164, decoded)
        counts['adpcm'] += 1
        return 0

    def create(a):
        desc = a(2)
        assert a(1) == device and get(desc) == 36
        if get(desc + 4) == 1:
            counts['primary'] += 1
        else:
            assert get(desc + 8) == expected, (current, get(desc + 8), expected)
            format_ptr = get(desc + 16)
            assert get(format_ptr + 4) == 44100 and get(format_ptr + 12) == 0x100004
            pairs.append((current, get(format_ptr + 20)))
        put(a(3), buffer)
        return 0

    def set_format(a):
        assert bytes(u.mem_read(a(2), 18)) == bytes(u.mem_read(fmt, 18))
        counts['format'] += 1

    def duplicate(a):
        assert a(1) == device and a(2) == buffer
        put(a(3), buffer)
        counts['duplicates'] += 1

    def lock(a):
        assert a(1) == buffer and a(3) == expected
        put(a(4), output_buffer)
        put(a(5), expected)

    def volume(a):
        assert a(1) == buffer
        volumes.append((current, signed(a(2))))

    def play(a):
        assert [a(i) for i in range(1, 5)] == [buffer, 0, 0, 0]
        events.append('play')

    def rewind(a):
        assert a(1) == buffer and a(2) == 0
        events.append('rewind')

    hook(0x1002F35D, alloc)
    hook(0x1002F218, array)
    hook(0x1002F427, lambda a: 0)
    hook(0x10033A90, fill)
    hook(0x10033C30, copy)
    hook(0x100307FE, lambda a: string(a, False))
    hook(0x10030198, lambda a: string(a, True))
    hook(0x101892E4, lambda a: 1, 20, True)
    hook(0x10051450, lambda a: 1)
    hook(0x10051870, lambda a: 1)
    hook(0x101896A8, task, indirect=True)
    hook(0x10189768, open_file, indirect=True)
    hook(0x1018975C, lambda a: 0, indirect=True)
    hook(0x10189760, read_file, indirect=True)
    hook(0x10189764, seek, indirect=True)
    hook(0x1002F294, lambda a: put(a(2), device), 12)
    hook(device + 0x100 + 24, lambda a: 0, 12, True)
    hook(device + 0x100 + 12, create, 16, True)
    hook(device + 0x100 + 20, duplicate, 12, True)
    hook(buffer + 0x100 + 56, set_format, 8, True)
    hook(buffer + 0x100, lambda a: put(a(3), buffer), 12, True)
    hook(buffer + 0x100 + 8, lambda a: 0, 4, True)
    hook(buffer + 0x100 + 44, lock, 32, True)
    hook(buffer + 0x100 + 76, lambda a: 0, 20, True)
    hook(buffer + 0x100 + 60, volume, 8, True)
    hook(buffer + 0x100 + 48, play, 16, True)
    hook(buffer + 0x100 + 52, rewind, 8, True)
    hook(buffer + 0x100 + 72, lambda a: events.append('stop'), 4, True)
    hook(0x1004F0F0, lambda a: 0)
    hook(0x1004F9F0, acm)
    hook(0x1004F0A0, lambda a: decoded, 4)
    observe(0x100524E0, lambda: initialized.append(digest(u.mem_read(get(0x10A71F9C), 0xA50730))))
    assert call(0x1006BFE0) & 255 == 1
    assert call(0x1006BFE0) & 255 == 0
    assert initialized == [snapshot[0]], 'constructor layout'
    owner = get(0x10A71F9C)
    assert seen == list(range(234)) and counts['adpcm'] == 187
    assert [counts[k] for k in ('task', 'extra', 'ssh', 'primary', 'format')] == [1] * 5
    assert [counts['alloc', n] for n in (0xA50730, 8, 104, 112)] == [1, 1, 6, 468]
    assert pairs == [(i, mask) for i in range(234) for mask in (3, 48)]
    assert counts['duplicates'] == 1352
    expected_volumes = []
    for index in range(234):
        frames, copies, group, db, _ = clips[index * 80]
        row = get(owner + (131728 if index else 130792) + index * 4)
        assert get(row + 52) == copies and get(row + 56) == 0
        assert struct.unpack('<h', u.mem_read(row + 14, 2))[0] == group
        expected_volumes.extend([(index, db)] * (copies * 2))
    assert volumes == expected_volumes, (
        'volume mismatch',
        next(((x, y) for x, y in zip(volumes, expected_volumes) if x != y), None),
    )
    raw = bytearray(u.mem_read(owner, 0xA50730))

    def normalize(offset, n):
        assert number(raw, offset)
        struct.pack_into('<I', raw, offset, n)

    normalize(4, 1)
    for i in range(234):
        normalize(130792 + i * 4, 2 * i + 1)
        normalize(131728 + i * 4, 2 * i + 2)
    for i in range(6):
        normalize(329460 + i * 4, i + 1)
    assert digest(raw) == snapshot[1], 'bound sound owner'
    assert digest(u.mem_read(0x12477EB0, 234 * 12)) == snapshot[2], 'reset rows'
    for a, b, c, volume_expected, pan_expected in controls:
        v = signed(call(0x10051F10, bits(a), bits(b), bits(c)))
        pan = signed(call(0x10051DD0, bits(a - 50), bits(b), bits(c)))
        assert v == volume_expected and pan == pan_expected, (a, b, c, v, pan, volume_expected, pan_expected)
    for slot in range(234):
        u.reg_write(AX, 8192 + slot * 80)
        events.clear()
        assert call(0x1006BC80, 50) == 234
        assert events[-6:] == ['stop', 'rewind', 'stop', 'rewind', 'play', 'play']
        group = clips[slot * 80][2]
        stopped = (
            sum(clips[i * 80][1] for i in range(1, 234) if clips[i * 80][2] == group)
            if slot and 0 <= group <= 15
            else 0
        )
        assert len(events) == 6 + 4 * stopped
    return dict(
        effects=len(seen),
        pcm=len(seen) - counts['adpcm'],
        adpcm=counts['adpcm'],
        volume_calls=len(volumes),
        channel_masks=len(pairs),
        voice_pairs=counts['duplicates'] // 2,
        pan_and_gain_cases=len(controls),
        play_calls=234,
        normalized_owner_bytes=len(raw),
        control_bytes=234 * 12,
    )


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'executable', 'dependencies', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((root / k).resolve()) for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    import pefile

    raw = (root / 'modules/reflecbeat.dll').read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected executable revision')
    image = pefile.PE(data=raw).get_memory_mapped_image()
    bank = (root / 'data/sound/sys_sd_rb6').resolve()
    assert bank.is_relative_to(root)
    snapshot, clips, controls, music = native_snapshot(args)
    results = compare(image, bank, snapshot, clips, controls)
    results['pcm_bytes_checked'] = validate_audio(image, bank, clips)
    results['sd9_files_checked'] = len(clips)
    results['default_frames'] = sum(clip[0] for k, clip in clips.items() if not k % 80)
    results['music_files'] = music
    report = dict(
        status='passed',
        game_sha256=GAME,
        **results,
        limits='Isolated game instructions. Original AVS file calls read immutable bytes, with fixture task admission, allocator, mixer, DirectSound device and ACM sizing. Native PCM digests checked separately against FFmpeg. System 2DX files checked by the native loader and play dispatcher only. No physical audio, latency, scene loop or original process comparison.'
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original sound owner, voice calls and PCM', results)


if __name__ == '__main__':
    main()

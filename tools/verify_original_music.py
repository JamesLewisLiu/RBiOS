"""Check the native 2DX loader, effect routing and stereo PCM pulls against FFmpeg in memory."""

from concurrent.futures import ThreadPoolExecutor
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

from verify_original_system_sound import GAME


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
    if hashlib.sha256((root / 'modules/reflecbeat.dll').read_bytes()).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from imageio_ffmpeg import get_ffmpeg_exe

    ffmpeg = get_ffmpeg_exe()
    paths = sorted((root / 'data/sound').rglob('*.2dx'))
    if len(paths) != 1375:
        raise ValueError('Expected the complete sound directory')
    inputs = []
    frames = 0
    for path in paths:
        if path.resolve() != path or not path.is_file():
            raise ValueError('Unexpected music file binding')
        with path.open('rb') as src:
            container = src.read(76)
            assert struct.unpack_from('<I', container, 20)[0] == 1
            src.seek(struct.unpack_from('<I', container, 72)[0])
            header = src.read(114)
            assert struct.unpack_from('<4sI', header) == (b'2DX9', 24)
            assert struct.unpack_from('<hh', header, 16) == (64, 1)
            assert struct.unpack_from('<HHI', header, 44) == (2, 2, 44100)
            assert (
                struct.unpack_from('<HH', header, 56) == (256, 4)
                and struct.unpack_from('<H', header, 62)[0] == 244
            )
            tag, n = struct.unpack_from('<4sI', header, 106)
            assert tag == b'data' and not n % 256
            count = n // 256 * 244
            frames += count
            inputs.append(f'{count} /{path.relative_to(root).as_posix()}\n')

    def native():
        return subprocess.check_output(
            [args.executable, '--music', root], input=''.join(inputs), text=True, timeout=1800
        ).splitlines()

    def compare(path):
        b = path.read_bytes()
        offset = struct.unpack_from('<I', b, 72)[0]
        length = struct.unpack_from('<I', b, offset + 8)[0]
        wave = b[offset + 24 : offset + 24 + length]
        proc = subprocess.run(
            [
                ffmpeg,
                '-v',
                'error',
                '-threads',
                '1',
                '-f',
                'wav',
                '-i',
                'pipe:0',
                '-map',
                '0:a:0',
                '-c:a',
                'pcm_s16le',
                '-f',
                'hash',
                '-hash',
                'md5',
                'pipe:1',
            ],
            input=wave,
            capture_output=True,
            check=True,
            timeout=60,
        )
        tag, checksum = proc.stdout.decode().strip().split('=')
        assert tag == 'MD5'
        return checksum

    with ThreadPoolExecutor(max_workers=3) as pool:
        actual = pool.submit(native)
        expected = list(pool.map(compare, paths))
    results = actual.result()
    assert len(expected) == len(results) == len(paths)
    for i, (a, b) in enumerate(zip(results, expected, strict=True)):
        if a != b:
            raise AssertionError(f'Stereo sample mismatch at ordinal {i}')
    counts = dict(files=len(paths), frames=frames, pcm_bytes=frames * 4, sample_rate=44100)
    report = dict(
        status='passed',
        game_sha256=GAME,
        **counts,
        limits='AVS mounted files, native synchronous 2DX loader and centered music play through the C++ render source. The sample digest reverses the nominal 50/127 gain; every last frame and following silent pull checked. No driver latency, physical speaker, original process or scene comparison.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS complete native music render and FFmpeg comparison', counts)


if __name__ == '__main__':
    main()

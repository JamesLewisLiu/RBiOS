"""Compare 10051960 with native pulls from a supplied 44.1 kHz stereo bank.

Set RBIOS_GAME_ROOT to the supplied build. Only the DirectSound status,
byte position and format queries use scratch receivers in the x86 fixture.
"""

import argparse
from pathlib import Path
import struct
import subprocess
import sys

from original_score_fixture import GAME_ROOT, ROOT, call, end, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)


def bank():
    # As in verify_original_music, the decoder keeps the final padded block.
    root = GAME_ROOT.resolve()
    paths = (p for p in (root / "data/sound").rglob("*.2dx") if p.is_file() and not p.is_symlink())
    path = max(paths, key=lambda p: p.stat().st_size)
    with path.open("rb") as src:
        index = src.read(76)
        assert struct.unpack_from("<I", index, 20)[0] == 1
        src.seek(struct.unpack_from("<I", index, 72)[0])
        header = src.read(114)
    assert struct.unpack_from("<4sI", header) == (b"2DX9", 24)
    assert struct.unpack_from("<HHI", header, 44) == (2, 2, 44100)
    block = struct.unpack_from("<H", header, 56)[0]
    samples = struct.unpack_from("<H", header, 62)[0]
    tag, size = struct.unpack_from("<4sI", header, 106)
    assert tag == b"data" and block and not size % block
    frames = size // block * samples
    assert frames > 427771
    return "/" + path.relative_to(root).as_posix(), frames


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def oracle(frames):
    stream, copies, voice, source, table = (scratch + i * 0x1000 for i in range(5, 10))
    # The library's stream pointer array starts at +329460.
    u.mem_map(scratch + 0x50000, 4096)
    put(0x10A71F9C, scratch)
    put(scratch + 329460, stream)
    put(stream + 4, source)
    put(stream + 12, copies)
    put(copies, voice)
    put(voice, table)
    put(source, table)
    u.reg_write(CW, 0x027F)

    def receiver(cpu, pc, size, slot):
        sp = cpu.reg_read(SP)
        owner, output = read(sp + 4), read(sp + 8)
        if slot == 36:
            assert owner == voice
            put(output, status)
            pop = 12
        elif slot == 16:
            assert owner == voice and status & 1 and read(sp + 12) == 0
            put(output, frame * 4)
            pop = 16
        else:
            assert owner == source and read(sp + 12) == 40 and read(sp + 16) == 0
            cpu.mem_write(output, struct.pack("<HHIIHHH", 1, 2, 44100, 176400, 4, 16, 0))
            pop = 20
        cpu.reg_write(AX, 0)
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + pop)

    hooks = []
    for slot in (36, 16, 20):
        pc = end + 0x400 + slot
        put(table + slot, pc)
        hooks.append(u.hook_add(UC_HOOK_CODE, receiver, slot, begin=pc, end=pc))

    # Include both directions of rounding relative to integer division,
    # the mixer's 9700 ms cutover, whole seconds and the final decoded frame.
    edges = {0, 44, 88, 441, 735, 1470, 354123, 427770, 1411244, frames}
    edges.update(range(0, frames, 44100))
    positions = sorted({p + d for p in edges for d in (-1, 0, 1) if 0 <= p + d <= frames})
    expected = {}
    try:
        for frame in positions:
            status = int(frame < frames)
            expected[frame] = call(0x10051960, (0,))
            # A loop flag alone is stopped. Playing at a wrapped cursor of
            # zero still reports one millisecond.
            status |= 4
            assert call(0x10051960, (0,)) == expected[frame], frame
        for frame in (0, 354123, frames - 1):
            for status in (0, 4):
                assert call(0x10051960, (0,)) == 0
    finally:
        for hook in hooks:
            u.hook_del(hook)
        u.mem_unmap(scratch + 0x50000, 4096)
    for frame, ms in ((0, 1), (88, 1), (89, 2), (441, 10), (735, 16), (354122, 8029),
                      (354123, 8029), (354124, 8030), (427769, 9699), (427770, 9700), (frames, 0)):
        assert expected[frame] == ms, (frame, expected[frame], ms)
    if frames > 1411244:
        assert expected[1411244] == 32001
    return expected


def main():
    suffix = ".exe" if sys.platform == "win32" else ""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oracle-only", action="store_true")
    parser.add_argument("--executable", type=Path, default=ROOT / ".build" / ("rboriginalsystemsound" + suffix))
    args = parser.parse_args()
    path, frames = bank()
    expected = oracle(frames)
    if not args.oracle_only:
        commands = f"{frames} {path}\n" + "".join(f"{frame}\n" for frame in expected)
        output = subprocess.check_output([args.executable, "--stream-cursor", GAME_ROOT],
                                         input=commands, text=True, timeout=120).splitlines()
        if len(output) != len(expected):
            raise AssertionError(f"Expected {len(expected)} cursor readings, got {len(output)}")
        for (frame, ms), line in zip(expected.items(), output):
            if int(line) != ms:
                raise AssertionError(f"Frame {frame}, x86 {ms} ms, native {line} ms")
    mode = "x86 only" if args.oracle_only else "x86 and native"
    print(f"PASS {len(expected)} stream positions through {frames} frames ({mode})")


if __name__ == "__main__":
    main()

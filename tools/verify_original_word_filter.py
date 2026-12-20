"""Compare read-only game word loading, CP932 normalization and predicates with MBR 2019121100."""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import json
import zlib

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'


def digest(data):
    return hashlib.md5(data, usedforsecurity=False).hexdigest()


def compare(args, raw, original):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_EIP as IP,
    )

    data = pefile.PE(data=raw).get_memory_mapped_image()
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, (len(data) + 4095) & ~4095)
    u.mem_write(0x10000000, data)
    u.mem_map(0x40000000, 0x1000000)
    stack = 0x40040000
    end = 0x40050000
    tmp = 0x40060000
    registry = 0x124A3E40
    pool = 0x40100000
    stub = end + 16
    current = original

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def text(p, n=128):
        return bytes(u.mem_read(p, n)).split(b'\0', 1)[0]

    def call(pc):
        u.reg_write(SP, stack)
        put(stack, end)
        u.emu_start(pc, end, count=15000000)
        assert u.reg_read(IP) == end, hex(u.reg_read(IP))
        return u.reg_read(AX) & 255

    def hook(p, fn, iat=False):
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
            uc.reg_write(SP, sp + 4)

        u.hook_add(UC_HOOK_CODE, dispatch, begin=p, end=p)

    def allocate(a):
        nonlocal pool
        n = a(1)
        p = pool
        pool += (n + 15) & ~15
        assert 0 < n < 0x40000 and pool < 0x40FF0000
        return p

    def copy(a):
        assert a(3) < 65536
        if a(3):
            u.mem_write(a(1), bytes(u.mem_read(a(2), a(3))))
        return a(1)

    def tokenize(a):
        p = a(1) or get(a(3))
        delim = text(a(2))
        assert delim in [b'\n', b',']
        d = bytes(u.mem_read(p, 8192))
        i = 0
        while d[i] in delim:
            i += 1
        if not d[i]:
            put(a(3), p + i)
            return 0
        j = i
        while d[j] and d[j] not in delim:
            j += 1
        if d[j]:
            u.mem_write(p + j, b'\0')
            j += 1
        put(a(3), p + j)
        return p + i

    def op(a):
        assert text(a(1)) == b'/data/others/taboo' and a(2) == 1 and a(3) == 420
        return 13

    def read(a):
        assert a(1) == 13 and a(3) == len(current)
        u.mem_write(a(2), current)
        return len(current)

    def strcpy(a):
        b = text(a(3), a(2))
        assert len(b) < a(2)
        u.mem_write(a(1), b + b'\0')

    # Keep the source checksum, vector growth and comparisons intact. Only
    # isolate CRT calls and the fixed AVS read path; never invoke a host DLL.
    for pc in (0x1002F35D, 0x1002F218):
        hook(pc, allocate)
    for pc in (0x1002F337, 0x1002F427, 0x1003005B):
        hook(pc, lambda a: 0)
    hook(0x100307FE, strcpy)
    hook(0x10033C30, copy)
    hook(0x1003300C, tokenize)
    hook(0x10033110, lambda a: int(text(a(1))))
    hook(0x10189768, op, True)
    hook(0x1018975C, lambda a: 0, True)
    hook(0x10189764, lambda a: len(current) if a(3) == 2 else 0, True)
    hook(0x10189760, read, True)

    def string(obj):
        pointer = obj + 4 if get(obj + 24) < 16 else get(obj + 4)
        n = get(obj + 20)
        assert n < 4096
        return bytes(u.mem_read(pointer, n))

    def words(i):
        start = registry + 24 * i
        return [string(p) for p in range(get(start + 12), get(start + 16), 28)]

    commands = []
    expected = []
    folded = []
    accepted = 0
    blocked = 0
    loads = 0

    def capture(uc, pc, size, ctx):
        folded.append(string(uc.reg_read(SP) + 0x2C))

    u.hook_add(UC_HOOK_CODE, capture, begin=0x10058895, end=0x10058895)

    def load(content=None):
        nonlocal current, loads
        current = original if content is None else content
        commands.append('L' if content is None else 'D ' + current.hex())
        success = call(0x10169980)
        groups = [words(i) for i in range(7)]
        payload = b''.join(w + b'\0' for group in groups for w in group)
        expected.append(' '.join(map(str, [success, *map(len, groups), digest(payload)])))
        loads += 1
        return success

    def query(value):
        nonlocal pool, accepted, blocked
        # Restore only temporary allocation space after each predicate.
        # The source does not retain the candidate or any input copies.
        saved = pool
        assert len(value) < 512 and b'\0' not in value
        u.mem_write(tmp, value + b'\0')
        u.reg_write(CX, tmp)
        result = call(0x10065A90)
        pool = saved
        assert len(folded) == 1 and result in (0, 1)
        commands.append('Q ' + (value.hex() or '-'))
        expected.append(f'{result} {digest(folded.pop())}')
        accepted += not result
        blocked += result
        return result

    call(0x101884C0)
    assert load()
    groups = [words(i) for i in range(7)]
    assert list(map(len, groups)) == [164, 6, 275, 401, 8, 6, 29]
    for group in groups[:6]:
        for entry in group:
            assert query(entry)
            query(b'x' + entry)
            query(entry + b'x')
            query(b'x' + entry + b'y')
    for item in groups[6]:
        query(b'Ab' + item + item + b'42')
    for ch in range(32, 127):
        query(bytes([ch]))
    for lead in (0x82, 0x83):
        for trail in range(0x40, 0xFD):
            query(bytes([lead, trail]) + b'AZ')
    query(b'')
    query(b'0' * 96)

    # Compare repeated and partially failed reads on the same live instance.
    def generated(body):
        while True:
            tag = zlib.crc32(body).to_bytes(4, 'big')
            if not any(c in tag for c in (0, 10)):
                return b'TAB' + tag + b'\n' + body
            body += b'\n'

    rows = b'1,abc,2,abc\n2,test\n3,def\n4,hook\n5,beg\n6,end\n'
    assert not load(b'BAD' + original[3:])
    assert not load(original[:-1] + b'!')
    assert not load(generated(b'1,2,3,4,5\n' + rows))
    assert not load(generated(b'1,2,3,4,5,6,7\n' + rows))
    assert not load(generated(b'1,2,3,4,5,6\n1,one,2,two,3\n'))
    assert not load(generated(b'1,2,3,4,5,6\n' + rows.split(b'6,end')[0]))
    assert load(generated(b'1,1,1,1,1,1\n' + rows))
    for value in (b'AbC', b'xabc', b'DEF', b'xTESTy', b'hook2', b'begin', b'xbeg', b'theend', b'endx', b''):
        query(value)
    assert load(generated(b'0,,0,0,,0,0,0,,\n\n' + rows + b'ignored\n'))
    assert load()
    # Only bounded input data travels via stdin. No raw tokens or user
    # candidates are written out, even on a comparison failure.
    proc = subprocess.run(
        [args.executable, '--batch', args.game_root],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=45,
    )
    assert proc.returncode == 0, 'Native word filter comparison failed'
    actual = proc.stdout.splitlines()
    assert len(actual) == len(expected)
    for index, (a, b) in enumerate(zip(actual, expected, strict=True)):
        if a != b:
            raise AssertionError(f'Word comparison mismatch at ordinal {index}')
    return dict(
        loads=loads,
        bytes=len(original),
        groups=list(map(len, groups[:6])),
        removals=len(groups[6]),
        predicates=accepted + blocked,
        accepted=accepted,
        blocked=blocked,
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
    raw = (root / 'modules/reflecbeat.dll').read_bytes()
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')
    path = root / 'data/others/taboo'
    if path.resolve() != path or path.stat().st_size != 8030:
        raise ValueError('Unexpected word file')
    results = compare(args, raw, path.read_bytes())
    report = dict(
        status='passed',
        game_sha256=GAME,
        **results,
        limits='Isolated CRT and AVS read hooks. Original parser, CRC, vectors, candidate transformations and comparison instructions. No live identity or name submission.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original word filter and CP932 comparisons', results)


if __name__ == '__main__':
    main()

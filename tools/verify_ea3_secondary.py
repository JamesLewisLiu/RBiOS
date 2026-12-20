"""Compare secondary EA3 workspace layout and allocation/release order with the original DLL."""

import argparse
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys
from verify_ea3_bootstrap import map_pair


def main():
    if not __debug__:
        raise RuntimeError('Instruction comparisons require assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / n).resolve())
        for n in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP, UC_X86_REG_EAX

    u, a, e, h, ex, arena, stack, end, put, get, cstr = map_pair(args.game_root)
    client = arena + 1024
    ops = {ex[n]: n for n in (15, 16, 232, 288, 291, 355, 356, 358, 359)}
    base = 0x9000000
    u.mem_map(base, 0x400000)

    def hook(uc, addr, size, unused):
        nonlocal block, mutex
        op = ops[addr]
        sp = uc.reg_read(UC_X86_REG_ESP)
        v = 0
        arg = lambda i: get(sp + 4 * i)
        if op == 232:
            assert arg(3) < 0x400000
            uc.mem_write(arg(1), bytes(arg(3)))
            v = arg(1)
        elif op == 288:
            assert not arg(2)
            n = arg(1)
            v = block
            block += max(64, (n + 63) & ~63)
            assert block < base + 0x400000
            alloc[v] = n
            uc.mem_write(v, bytes(max(1, n)))
            seq.append(n)
        elif op == 291:
            seq.append(-alloc.pop(arg(1)))
        elif op == 15:
            mutex += 1
            v = 0x60000 + mutex
            locks.append(v)
            seq.append('lock')
        elif op == 16:
            locks.remove(arg(1))
            seq.append('unlock')
        elif op in (355, 359):
            raise RuntimeError('stop: ' + str(op))
        uc.reg_write(UC_X86_REG_EIP, arg(0))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EAX, v & 0xFFFFFFFF)

    for addr in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def call(off, *args):
        sp = stack + 58000
        u.mem_write(sp, struct.pack('<' + 'I' * (len(args) + 1), end, *args))
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(e + off, end, count=400000)
        assert u.reg_read(UC_X86_REG_EIP) == end

    expected = []
    commands = []
    scenarios = list(
        itertools.product((0, 1, 2, 3, 8, 256, 257), (16, 2000), (512, 3000), (0, 1, 5), (1, 10))
    )
    scenarios.extend(itertools.product((1, 258, 24), (64, 512), (64,), (254, 255, 256, 257), (3,)))
    for count, conf, opt, slots, entries in scenarios:
        slots8 = (slots + 1) & 255
        block = base
        mutex = 0
        alloc = {}
        seq = []
        locks = []
        put(e + 0x59732, entries)
        call(0x15D40, arena, count, conf, opt, slots, client)
        n = count & 255
        assert get(e + 0x57820) & 255 == get(e + 0x58FDC) & 255 == get(e + 0x58FA0) & 255 == n
        assert get(e + 0x57828) == client
        if n:
            assert (
                seq
                == [312 * n, 48 * n]
                + [conf, opt, 'lock', 24 * slots8] * n
                + [60 * n, 4 * n]
                + [8, 604 * entries, 604 * entries] * n
            )
            for i in range(n):
                pos = get(e + 0x58FE0) + 48 * i
                assert (
                    get(pos + 4) == conf
                    and get(pos + 16) == opt
                    and get(pos + 36) == locks[i]
                    and get(pos + 43) & 255 == slots8
                )
                assert [alloc[get(pos + k)] for k in (8, 20, 44)] == [conf, opt, 24 * slots8]
                refs = get(get(e + 0x58FA8) + 4 * i)
                assert alloc[get(refs)] == alloc[get(refs + 4)] == 604 * entries
        else:
            assert not seq
        call(0x15CE0)
        assert not get(e + 0x57828) and not alloc and not locks
        if n:
            assert seq[-(4 + 7 * n) :] == [-60 * n] + [-604 * entries, -604 * entries, -8] * n + [-4 * n] + [
                -24 * slots8,
                'unlock',
                -opt,
                -conf,
            ] * n + [-48 * n, -312 * n]
        commands.append(f'{count} {conf} {opt} {slots} {entries}')
        expected.append(' '.join(map(str, [n, *seq])))
    result = subprocess.run(
        [str(args.executable), '--batch'],
        input='\n'.join(commands) + '\n',
        text=True,
        capture_output=True,
        timeout=90,
    )
    if result.returncode:
        raise RuntimeError(result.stderr[:200])
    rows = result.stdout.splitlines()
    assert len(expected) == len(commands) == len(rows)
    for i, (original, native) in enumerate(zip(expected, rows)):
        if original != native:
            raise AssertionError(f'Client workspace trace differs at case {i} ({commands[i]})')
    counts = dict(
        owner_cases=len(expected),
        zero_count=sum(line == '0' for line in expected),
        max_owners=max(int(line.split()[0]) for line in expected),
    )
    report = dict(
        status='passed',
        dll_sha256=h,
        **counts,
        limits='Original secondary POS and package workspace allocation and shutdown with synthetic capacity inputs, heap, locks and logs. No active secondary sessions or remote requests.',
    )
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print('PASS EA3 secondary client comparisons', counts)


if __name__ == '__main__':
    main()

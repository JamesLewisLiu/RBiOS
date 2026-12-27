"""Compare the six ordered stage award selectors at 10160590.

The probe captures 100087B0 before application. Native checks also check
the item state and notification bit after the in-memory grant.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDI, UC_X86_REG_EIP, UC_X86_REG_ESP
from verify_original_guest import DIGEST


def cases():
    cards = {927: 56, 928: 57, 926: 58, 929: 59, 930: 60, 931: 61, 932: 62}
    for song in (700, 662, 852, 884, 888, 891, 894, 895, 896, 864, 853, 870, 908, 914, 212, *cards):
        available = int(song in cards or song in (870, 908, 914))
        diff = 3 if song == 864 else 0
        prior = 614 if song == 212 else 945
        for mode in (0, 1):
            for hit in (0, 1):
                yield (song, diff, mode, 1, 27, prior, 2 + hit, 89 + hit,
                       available, cards.get(song, 0), 8 + hit, 0)
    # Round four and the chart clear both request song 864. The
    # subsequent result window must keep a single notice for this pair.
    yield (864, 3, 0, 4, 27, 945, 3, 90, 0, 0, 0, 0)
    for phase in (1, 2, 3, 10, 11):
        for song, diff, prior in [(852, 0, 945), (864, 3, 945), (212, 0, 834), (212, 0, 833)]:
            yield (song, diff, 0, 2, phase, prior, 3, 90, 0, 0, 0, 0)
    for played in (4, 5, 9, 10, 14, 15, 19, 20):
        for hits in (89, 90):
            yield (700, 0, 0, 4, 27, 945, 3, hits, 0, 0, 0, played)


def verify(module, native):
    raw = module.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x600000)
    stages, phase, records = 0x20002000, 0x20008000, 0x20010000
    items, music, chara = 0x20100000, 0x20200000, 0x20450000
    stack, end = 0x205f0000, 0x205f1000

    def put(a, *values):
        u.mem_write(a, struct.pack(f"<{len(values)}I", *values))

    def word(a):
        return int.from_bytes(u.mem_read(a, 4), "little")

    for dest, src in [(0x10a71058, stages), (0x10a71054, phase), (0x10a71060, items),
                      (0x10a71070, music), (0x10a71074, records), (0x10a710c0, chara)]:
        put(dest, src)
    for i in range(15):
        put(items + 4 + 4*i, items + 0x10000 + 0x8000*i)

    def append(cpu, ip, size, unused):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        assert cpu.reg_read(UC_X86_REG_EDI) == row + 1752
        group, serial, state, mask, extra = struct.unpack("<5I", u.mem_read(word(sp+4), 20))
        assert state == 2 and extra == 0
        awards.extend((group, serial, mask))
        cpu.reg_write(UC_X86_REG_ESP, sp + 8)
        cpu.reg_write(UC_X86_REG_EIP, word(sp))

    def track(cpu, ip, size, unused):
        order.append(ip)

    u.hook_add(UC_HOOK_CODE, append, begin=0x100087b0, end=0x100087b0)
    sequence = [0x100aedf0, 0x100aec40, 0x100ae8a0, 0x100a7ac0, 0x100a7990, 0x100a78d0, 0x100a7670]
    for pc in sequence:
        u.hook_add(UC_HOOK_CODE, track, begin=pc, end=pc)
    rows = list(cases())
    inputs = "".join(" ".join(map(str, line)) + "\n" for line in rows)
    output = subprocess.check_output([native, "--stage-awards", module], input=inputs, text=True)
    lines = output.splitlines()
    assert len(rows) == len(lines)
    group_songs = [i for i in range(945) if word(0x101b4198 + 556*i + 12) & 64]
    total = 0
    for case, line in zip(rows, lines):
        song, diff, mode, number, limit, prior, clear, hits, owned, card, uses, played = case
        u.mem_write(records + 4, bytes(148*945*4))
        for s in group_songs[:played]:
            for d in (0, 1):
                put(records + 16 + 148*(s + 945*d), 3)
        index = int(prior < 945)
        row = stages + 4 + 1780*index
        rec = records + 4 + 148*(song + 945*diff)
        put(rec + 140, 2*owned)
        put(phase + 20, limit)
        rule = music + 0x1ebe18 + 144*word(0x101b4198+556*song)
        put(rule + 24, 1, 2, 2, 2, 2)
        put(rule + 44 + 4*diff, 100)
        put(rule + 76 + 4*diff, 10)
        put(stages + 10684, index)
        put(stages + 12, prior)
        put(row, mode, number, song, diff, diff)
        put(row + 1536, 90, hits)
        put(row + 1516, clear)
        put(row + 840, card)
        put(chara + 4, card, uses, 0, 0)
        put(stack, end)
        u.reg_write(UC_X86_REG_ESP, stack)
        awards, order = [], []
        u.emu_start(0x10160590, end, count=1000000)
        assert u.reg_read(UC_X86_REG_EIP) == end and order == sequence
        actual = list(map(int, line.split()))
        # The probe intercepts the vector push. The native call applies
        # the grants, so compare status separately for the played chart.
        status = word(rec + 140)
        for j in range(0, len(awards), 3):
            group, target, mask = awards[j:j+3]
            if not group and target == song and mask & (1 << diff):
                status = 2
        expected = [status, len(awards)//3, *awards]
        assert expected == actual, (case, expected, actual)
        total += len(awards)//3
    print(f"PASS {len(rows)} stage award cases and {total} ordered original grants")

    # The result worker calls three short-circuiting loops and a single
    # independent package request. Keep the real phase test and the
    # original 100FDDE0 guest parameter check in the reference path.
    requests = []
    guest = 0x20460000

    def package(cpu, ip, size, unused):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        if ip == 0x10084d10:
            value = guest
        else:
            requests.append(cpu.reg_read(UC_X86_REG_EDI))
            value = int(len(requests) != failure)
        cpu.reg_write(UC_X86_REG_EAX, value)
        cpu.reg_write(UC_X86_REG_ESP, sp + 4)
        cpu.reg_write(UC_X86_REG_EIP, word(sp))

    for pc in (0x100b2a40, 0x10084d10):
        u.hook_add(UC_HOOK_CODE, package, begin=pc, end=pc)
    trials = [(mode, progress, fail) for mode in range(3) for progress in (1, 2) for fail in range(18)]
    inputs = "".join(f"{mode} {progress} {fail}\n" for mode, progress, fail in trials)
    actual = subprocess.check_output([native, "--result-packages", module], input=inputs, text=True)
    assert len(actual.splitlines()) == len(trials)
    for (mode, progress, failure), line in zip(trials, actual.splitlines()):
        requests.clear()
        put(stages + 10684, 0)
        put(stages + 4, mode)
        put(phase + 52, progress)
        put(stack, end)
        u.reg_write(UC_X86_REG_ESP, stack)
        u.emu_start(0x100c1b00, end, count=10000)
        assert u.reg_read(UC_X86_REG_EIP) == end and u.reg_read(UC_X86_REG_ESP) == stack + 4
        assert requests == list(map(int, line.split())), (mode, progress, failure, requests, line)
    print(f"PASS {len(trials)} result resource sequences including each failed request")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("native", type=Path)
    args = parser.parse_args()
    verify(args.module, args.native)

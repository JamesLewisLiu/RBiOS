"""Run the original music eligibility, category, initial sort and group callbacks.

The only substitutes are memory clearing, a fixed clock and the view reset
tested in verify_original_music_panels.py. The CRT sort runs in the pinned PE.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def original(image, mode, restore=None):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    base = 0x20000000
    cpu.mem_map(base, 0x800000)
    music, records, stages, account = base, base+0x300000, base+0x400000, base+0x410000
    config, cabinet, favorites = base+0x420000, base+0x430000, base+0x440000
    catalog, folder = base+0x500000, base+0x600000
    stack, end = base+0x7F0000, base+0x7FF000

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    for address, value in (
        (0x10A71058, stages), (0x10A7105C, account), (0x10A7106C, config),
        (0x10A71070, music), (0x10A71074, records), (0x10A71078, cabinet),
        (0x10A710AC, favorites), (0x1247C5E0, mode), (config+80, mode),
        (catalog+4, folder), (folder+12, 7), (folder+36, mode),
        (folder+629728, 328), (folder+629720, 3), (folder+629716, 5),
        (folder+629724, 768), (folder+629748, 0x3F800000), (cabinet+20, 2),
    ):
        put(address, value)
    for i in range(30):
        cpu.mem_write(favorites+6+i*2, struct.pack("<H", i*31 % 945))
    if restore:
        sort, category, song, difficulty, plays, stage, favorites_count = restore
        scene, views = base+0x470000, base+0x480000
        put(stages+0x29BC, stage)
        put(account+32, plays)
        put(0x1247C5F0, sort)
        put(0x1247C5F4, category)
        put(0x1247C58C, difficulty)
        put(0x1036C990, views)
        put(0x1036C99C, 60)
        for i in range(60):
            put(views+i*204, 0x1028F7DC)
        put(scene+184, catalog)
        put(scene+416, song)
        put(scene+420, difficulty)
        put(folder, 0x1028F640)
        cpu.mem_write(favorites+6, bytes([255])*60)
        for i in range(favorites_count):
            put_id = i*31 if i else song
            cpu.mem_write(favorites+6+2*i, struct.pack("<H", put_id))
    for i in range(945):
        rule = music+0x1EBE18+144*i
        put(rule+24, 5)
        put(music+0x1BAF84+4*i, i*17 % 53)
        for j in range(4):
            k = i+945*j
            put(rule+28+4*j, -1 if (i+j) % 11 else 3)
            r = records+4+148*k
            put(r+140, 0 if mode == 3 else (k+j) % 3)
            for side in range(2):
                seed = k+13*side
                put(r+(52 if side else 8), seed % 15)
                put(r+(56 if side else 12), seed % 5)
                put(r+(64 if side else 20), seed*711 % 10001)
                put(r+(68 if side else 24), seed*23 % 13000)
                put(r+(72 if side else 32), seed % 31 if seed % 7 else -1)
                put(r+(76 if side else 36), seed % 4)
            put(r+128, k % 6)
            if restore:
                put(r+144, (k*23+7) % 119)
    for i in range(3780):
        put(folder+477792+4*i, folder+9072+124*i)

    def hook(u, address, size, unused):
        sp = u.reg_read(SP)
        value = 0
        if address == 0x10033A90:
            value = word(sp+4)
            u.mem_write(value, bytes([word(sp+8)])*word(sp+12))
        elif address == 0x10065110:
            value = 1483228800
        u.reg_write(AX, value)
        u.reg_write(SP, sp+(8 if address == 0x1011E380 else 4))
        u.reg_write(IP, word(sp))

    for address in (0x10033A90, 0x10065110, 0x10124650, 0x1011E380):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    def run(entry, eax, *args):
        cpu.reg_write(SP, stack)
        cpu.reg_write(CW, 0x37F)
        cpu.reg_write(AX, eax)
        cpu.reg_write(SI, scene if entry == 0x100E3160 else folder)
        put(stack, end)
        for i, arg in enumerate(args):
            put(stack+4+4*i, arg)
        try:
            cpu.emu_start(entry, end, count=70000000)
        except Exception as e:
            raise ValueError(f"{entry:08x} stopped at {cpu.reg_read(IP):08x}") from e
        if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+4+4*len(args):
            raise ValueError(f"Incomplete call {entry:08x} at {cpu.reg_read(IP):08x}")
        return cpu.reg_read(AX)

    run(0x10120390, 0)
    run(0x101200F0, 0, catalog)
    run(0x10120630, 34, catalog, -1)
    run(0x10125480, 7)
    run(0x10124720, 0)
    cpu.mem_write(folder+9, b"\x01")
    put(folder+32, -1)
    run(0x10125180, 0, folder)
    put(folder+32, run(0x10124C10, folder, 0, 0))
    previous_count = word(folder+28)
    if restore:
        run(0x100E3160, 0)
        put(folder, 0)
        if word(0x1247C5F4) != word(folder+629712):
            raise ValueError("Category handoff mismatch")
    # Replace guest pointers by the native catalog IDs and in-folder offsets.
    put(catalog+4, 0)
    count = word(folder+28)
    for i in range(max(count, previous_count)):
        field = folder+9072+i*124+20
        row, rem = divmod(word(field)-0x101B4198, 556)
        if rem or not 0 <= row < 945:
            raise ValueError("Invalid song reference")
        put(field, row+1)
    for start, length in ((477792, 3780), (492912, count)):
        for i in range(length):
            ref = folder+start+4*i
            put(ref, word(ref)-folder)
    return bytes(cpu.mem_read(catalog, 0x2F3F4)), bytes(cpu.mem_read(folder, 0x99C24))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--matrix", action="store_true", help="Check each sort against all 43 category requests")
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    native = subprocess.check_output(
        [str(args.executable.resolve()), "--music-folders", str(args.module)]
    )
    cursor = 0
    for mode in range(4):
        catalog, folder = original(image, mode)
        for name, expected in (("catalog", catalog), ("folder", folder)):
            actual = native[cursor:cursor+len(expected)]
            cursor += len(expected)
            if actual != expected:
                index = next((i for i, (a,b) in enumerate(zip(actual, expected)) if a != b), len(actual))
                raise ValueError(f"Mode {mode} {name} +{index:#x}, native {actual[index:index+8].hex()}, "
                                 f"original {expected[index:index+8].hex()}")
        print("PASS mode", mode, "43 categories,", struct.unpack_from("<I", folder, 28)[0], "entries")
    if cursor != len(native):
        raise ValueError("Unexpected native data")

    # mode, sort, category, song, difficulty, play count, stage, favorites
    cases = [
        (0, 0, 34, 435, 1, 2, 0, 30),
        (1, 1, 35, 111, 1, 2, 0, 30),
        (2, 2, 34, 111, 2, 2, 0, 30),
        (0, 3, 35, 435, 1, 1, 1, 30),
        (1, 4, 34, 435, 1, 3, 1, 30),
        (2, 5, 34, 435, 1, 3, 0, 30),
        (1, 6, 35, 435, 1, 5, 1, 30),
        (0, 7, 37, 435, 1, 1, 0, 30),
        (1, 3, 14, 111, 1, 4, 0, 30),
        (0, 7, 36, 435, 1, 3, 0, 1),
        (2, 0, 36, 435, 1, 3, 1, 10),
        (3, 2, 34, 111, 0, 2, 0, 30),
    ]
    verify_saved(image, args, cases)
    print("PASS", len(cases), "saved folders including all eight sorts, first visit and empty fallback")
    if args.matrix:
        for sort in range(8):
            cases = [((category+sort) % 3, sort, category, 435, 1, 3, 1, 30) for category in range(43)]
            verify_saved(image, args, cases)
            print("PASS sort", sort, "across 43 requested categories")


def verify_saved(image, args, cases):
    request = "".join(" ".join(map(str, row))+"\n" for row in cases).encode()
    native = subprocess.check_output(
        [str(args.executable.resolve()), "--restore-folders", str(args.module)], input=request
    )
    cursor = 0
    for case in cases:
        catalog, folder = original(image, case[0], case[1:])
        for name, expected in (("catalog", catalog), ("folder", folder)):
            actual = native[cursor:cursor+len(expected)]
            cursor += len(expected)
            if expected != actual:
                k = next((i for i, (a, b) in enumerate(zip(expected, actual)) if a != b), len(actual))
                raise ValueError(f"Restore {case} {name} +{k:#x} native {actual[k:k+8].hex()}, "
                                 f"original {expected[k:k+8].hex()}")
    if cursor != len(native):
        raise ValueError("Unexpected saved folder length")


if __name__ == "__main__":
    main()

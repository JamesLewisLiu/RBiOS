"""Compare 1015FD60, 1008FAD0 and 1008FA90 with isolated synthetic actors.

The clock has a fixed return value. The incoming collection and ghost
links are clear here. Mounted tests exercise the collection separately.
"""
import argparse
import hashlib
import io
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EDI as DI,
    UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def verify(module, native):
    raw = module.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x20000)
    row, game, controller, score, header, entries = [0x20004000 + i*0x1000 for i in range(6)]
    stack, end = 0x2001e000, 0x2001f000

    def put(ptr, *values):
        u.mem_write(ptr, struct.pack(f"<{len(values)}I", *(x & 0xffffffff for x in values)))

    def now(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        cpu.reg_write(AX, 1672531200)
        cpu.reg_write(SP, sp + 4)
        cpu.reg_write(IP, int.from_bytes(cpu.mem_read(sp, 4), "little"))

    u.hook_add(UC_HOOK_CODE, now, begin=0x10065110, end=0x10065110)

    def call(pc, *args):
        put(stack, end, *args)
        u.reg_write(SP, stack)
        u.emu_start(pc, end, count=10000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4*(len(args)+1)

    def equal(trial, label, expected, actual):
        if expected != actual:
            index = next(i for i, pair in enumerate(zip(expected, actual)) if pair[0] != pair[1])
            raise AssertionError((trial, label, index, expected[index:index+4], actual[index:index+4]))

    u.reg_write(CW, 0x37f)
    put(0x10a71058, row - 4)
    put(0x12479290, controller)
    put(game + 64, header)
    put(game + 80, controller)
    put(game + 92, 0, 3)
    put(controller + 20, score)
    # 1780-byte stage and 76-byte recording, before and after the call.
    actual = io.BytesIO(subprocess.check_output([native, "--stage-results"]))
    for trial in range(256):
        u.mem_write(row, actual.read(1780))
        before = actual.read(76)
        u.mem_write(header, before)
        put(header + 64, entries)
        put(header + 68, 6)
        u.mem_write(entries, b"\xff\x7f\0\x06"*6)
        for i in range(7):
            u.reg_write(AX, header)
            u.reg_write(CX, (trial + i) % 5)
            call(0x1008fad0, 40 + i//2, i%2, 4 if i%2 else 3)
        u.reg_write(AX, header)
        u.reg_write(DI, 40)
        call(0x1008fa90)
        for i in range(2):
            player = 0x2000b000 + i * 256
            put(controller + 12 + 4*i, player)
            hits = 90 if trial%4 == i else (trial*7 + 13*i)%90
            put(player, hits, 0, 0, 10, 90 - hits, 0, (trial+i)%4)
            put(player + 64, 12000 if trial%9 == 3 else 70, trial + 500*i)
            put(player + 84, 100, 10, 2)
            put(player + 104, trial%4 == i)
            put(player + 116, trial%13 == i, 0x3f400000)
            put(player + 128, trial%11 == i)
            put(score + 116 + 4*i, 11 + trial + i)
            put(score + 4*i, (777 if trial%3 == 0 else (trial*(i+4)*97)%12000) - 5)
        u.mem_write(score + 20, struct.pack("<5f", *(((trial+i)%7-3)*.75 for i in range(5))))
        call(0x1015fd60, game)
        put(header + 64, 0)
        equal(trial, "stage", u.mem_read(row, 1780), actual.read(1780))
        equal(trial, "header", u.mem_read(header, 76), actual.read(76))
        equal(trial, "cells", u.mem_read(entries, 24), actual.read(24))
    assert not actual.read()
    print("PASS 256 stage result records, 512 player summaries, 256 recording headers and 1536 event cells")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("native", type=Path)
    args = parser.parse_args()
    verify(args.module, args.native)

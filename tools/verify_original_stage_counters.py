"""Check the offline 101615B0 parameter writes with the supplied module.

Run the original grade, medal, level, date and counter functions. Replace
the key-zero map lookup with one guest page and supply a controlled clock.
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
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def verify(module, native):
    raw = module.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 0x1000)  # 100AB290 saves and restores the FS exception head
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x400000)
    row, game, controller, actor, guest = [0x20001000 + i*0x4000 for i in range(5)]
    music, stack, end = 0x20100000, 0x203fe000, 0x203ff000

    def put(ptr, *values):
        u.mem_write(ptr, struct.pack(f"<{len(values)}I", *values))

    def word(ptr):
        return int.from_bytes(u.mem_read(ptr, 4), "little")

    def service(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        if pc == 0x10084d10:
            assert cpu.reg_read(CX) == 0
            cpu.reg_write(AX, guest)
        else:
            cpu.reg_write(AX, now)
        cpu.reg_write(SP, sp + 4)
        cpu.reg_write(IP, word(sp))

    for pc in (0x10084d10, 0x10065110):
        u.hook_add(UC_HOOK_CODE, service, begin=pc, end=pc)
    put(0x10a71058, row-4)
    put(0x10a71070, music)
    put(0x12478ff0, 0)
    put(guest + 12 + 4*38, 8)  # pre-existing mode title limit in the host fixture
    put(game + 80, controller)
    put(controller + 12, actor)
    u.reg_write(CW, 0x37f)
    actual = io.BytesIO(subprocess.check_output([native, "--stage-counters", module]))
    for trial in range(224):
        u.mem_write(row, actual.read(1780))
        level, now = struct.unpack("<II", actual.read(8))
        song, diff = word(row + 8), word(row + 12)
        put(music + 0x1ebe18 + 144*song + 28 + 4*diff, level)
        great = int(trial%4 >= 2)
        put(actor, 10-great, great, 0, 0, 0, 0, trial%3)
        put(actor + 84, 10, 0, 2)
        put(actor + 104, int(trial%8 != 1))
        put(stack, end, game)
        u.reg_write(SP, stack)
        u.emu_start(0x101615b0, end, count=50000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack+8
        expected = u.mem_read(guest + 12, 1024)
        got = actual.read(1024)
        assert expected == got, (trial, [
            (k, expected[4*k], got[4*k]) for k in range(256)
            if expected[4*k:4*k+4] != got[4*k:4*k+4]])
    assert not actual.read()
    assert all(word(guest+12+4*i) for i in [0, 13, 14, 15, 16, 17, *range(19, 26), *range(27, 35)])
    print("PASS 224 offline parameter updates, 256 words per step, 21 counters exercised")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("native", type=Path)
    args = parser.parse_args()
    verify(args.module, args.native)

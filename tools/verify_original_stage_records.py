"""Verify offline 1015F3E0 updates to the in-memory music and shop owners.

The original PE uses controlled AVS time and bounded name copies. Only
occupied entries participate in the ranked reference comparison. Stack
padding and the indeterminate prior rank of a new entry are excluded.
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
    UC_X86_REG_EAX as AX, UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP,
)
from verify_original_guest import DIGEST


def verify(module, native):
    raw = module.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x800000)
    row, records, boards, music = 0x20001000, 0x20010000, 0x20100000, 0x20500000
    stack, end, copy = 0x207fe000, 0x207ff000, 0x207ff100

    def put(ptr, value):
        u.mem_write(ptr, struct.pack("<I", value))

    def word(ptr):
        return int.from_bytes(u.mem_read(ptr, 4), "little")

    def service(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        if pc == copy:
            dst, src, length = struct.unpack("<III", u.mem_read(sp + 4, 12))
            assert length == 17
            name = bytes(u.mem_read(src, length)).split(b"\0")[0]
            u.mem_write(dst, name.ljust(length, b"\0"))
            cpu.reg_write(AX, dst)
        else:
            cpu.reg_write(AX, 1000 + trial)
        cpu.reg_write(SP, sp + 4)
        cpu.reg_write(IP, word(sp))

    for pc in (copy, 0x10065110):
        u.hook_add(UC_HOOK_CODE, service, begin=pc, end=pc)

    def run(pc):
        put(stack, end)
        u.reg_write(SP, stack)
        u.emu_start(pc, end, count=200000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4

    put(0x10189720, copy)
    for address, value in ((0x10a71058, row-4), (0x10a71074, records),
                           (0x10a71084, boards), (0x10a71070, music)):
        put(address, value)
    rules = music + 0x1ebe18 + 144*42
    put(rules+48, 144)
    put(rules+80, 44)
    target = records + 4 + 148*(42 + 945)
    board = boards + 4 + 1044*(4*42 + 1)
    u.reg_write(AX, board)
    run(0x10080e80)
    actual = io.BytesIO(subprocess.check_output([native, "--stage-records"]))
    u.mem_write(target, actual.read(148))
    for trial in range(128):
        u.mem_write(row, actual.read(1780))
        run(0x1015f3e0)
        reference = u.mem_read(target, 148)
        observed = actual.read(148)
        assert reference == observed, (trial, "music", [
            i for i in range(148) if reference[i] != observed[i]])
        slots = actual.read(960)
        count = int.from_bytes(actual.read(4), "little")
        assert count == word(board + 1040)
        for i in range(count):
            offset = int.from_bytes(actual.read(4), "little")
            assert word(board + 960 + 4*i) == board + offset, (trial, "order", i)
            start = i * 48
            entry = u.mem_read(board + start, 48)
            result = slots[start:start+48]
            assert (entry[:17], entry[20:28], entry[32:]) == (
                result[:17], result[20:28], result[32:]), (trial, "entry", i)
    assert not actual.read()
    print("PASS 128 music record updates and ordered shop boards, including ties and replacement")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("native", type=Path)
    args = parser.parse_args()
    verify(args.module, args.native)

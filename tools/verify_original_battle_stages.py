"""Verify 100E3BD0 -> 100E3A50 against the supplied PE in isolated guest memory.

The original callbacks pack the filter groups, copy both configuration
windows, reset the current stage, choose the CPU, and populate both players.
Only the host boundary, empty vector storage and display calls are controlled.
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
    UC_X86_REG_EBP as BP, UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def cases():
    scores = (0, 5499, 5500, 6499, 6500, 7999, 8000, 8999, 9000, 9299, 9300,
              9499, 9500, 9548, 9549, 9550, 9648, 9649, 9650, 9749, 9750,
              9799, 9800, 9849, 9850, 9949, 9950, 10000, 10001)
    grades = (0, 6, 7, 11, 12, 18, 19, 23, 24, 35, 36, 40, 41, 44, 45, 47, 48, 59)
    for i in range(512):
        yield (i, grades[i % len(grades)], (i*197+7) % 945, (i//4) % 4, (i//3) % 7, i % 4,
               0 if i % 5 == 0 else 2, 0 if i % 3 == 0 else 1,
               scores[i % len(scores)], scores[(i*7) % len(scores)], (i*7919+1) & 0xffffffff)


def compare(image, native, samples):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    base = 0x20000000
    cpu.mem_map(base, 0x200000)
    account, profile, config, cabinet, items, scene, menu, render, chat, net, stages, records = (
        base+i*4096 for i in (0, 1, 2, 3, 4, 9, 10, 11, 12, 13, 20, 32)
    )
    end, stack = base+0x130000, base+0x150000

    def put(p, value):
        cpu.mem_write(p, struct.pack("<I", value & 0xffffffff))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def string(p):
        return bytes(cpu.mem_read(p, 64)).split(b"\0")[0]

    def take(n):
        value = native.read(n)
        if len(value) != n:
            raise ValueError("Incomplete fixture")
        return value

    for p, value in ((0x10A7105C, account), (0x10A71068, profile), (0x10A7106C, config),
                     (0x10A71078, cabinet), (0x10A71060, items), (0x10A71058, stages),
                     (0x10A71074, records), (0x12477E84, net), (0x12478FF0, 0),
                     (0x10A57F58, menu), (0x10A57DD8, render), (scene, 0x1029090C),
                     (scene+244, chat), (chat, 0x1028FF34), (0x10189720, end+16),
                     (0x10189718, end+32)):
        put(p, value)
    for i in range(4):
        p = base+0x5000+4096*i
        put(items+0x28+4*i, p)
        cpu.mem_write(p, take(48))

    def hook(u, pc, size, _):
        sp = u.reg_read(SP)
        result = pop = 0
        if pc == 0x10065110:
            result = 1672531200
        elif pc == 0x100954F0:
            result = 13
        elif pc == 0x10010630:
            result = word(sp+4)
            put(result, base+0x17100)
            put(result+12, base+0x17200)
            put(result+16, base+0x17200)
            put(result+20, base+0x17300)
            pop = 4
        elif pc == end+16:
            dst, src, cap = (word(sp+i) for i in (4, 8, 12))
            if cap not in (17, 25, 33):
                raise ValueError("Unexpected label capacity")
            u.mem_write(dst, string(src)[:cap].ljust(cap, b"\0"))
            result = dst
        elif pc == end+32:
            result = int(string(word(sp+4)) != string(word(sp+8)))
        elif pc == 0x1002F823:
            text = string(word(sp+16))+string(word(sp+20))
            u.mem_write(word(sp+4), text+b"\0")
            result = len(text)
        elif pc == 0x10033A90:
            dst, value, count = (word(sp+i) for i in (4, 8, 12))
            if count > 4096:
                raise ValueError("Unexpected clear")
            u.mem_write(dst, bytes([value & 255])*count)
            result = dst
        elif pc in (0x10068190, 0x1010AF20):
            if word(sp+4):
                raise ValueError("Nonzero scene exit argument")
            pop, result = 4, 1
        elif pc == 0x10096490:
            result = base+0x1A000
        elif pc == 0x10096190:
            display.append(word(sp+4))
        elif pc == 0x10096110:
            display.append(u.reg_read(AX))
        elif pc not in (0x1002F337, 0x1002F427, 0x1001AC20, 0x10097E50):
            raise ValueError(hex(pc))
        u.reg_write(AX, result)
        u.reg_write(IP, word(sp))
        u.reg_write(SP, sp+4+pop)

    for pc in (0x10065110, 0x100954F0, 0x10010630, end+16, end+32, 0x1002F823,
               0x10033A90, 0x10068190, 0x1010AF20, 0x10096490, 0x10096190, 0x10096110,
               0x1002F337, 0x1002F427, 0x1001AC20, 0x10097E50):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    levels = set()
    for trial in samples:
        i, grade, song, diff, stage, mode = trial[:6]
        for p, size in ((account, 168), (profile, 3892), (config, 232), (cabinet, 340),
                        (records+4+148*(song+945*diff), 148), (0x1247C580, 280),
                        (scene+424, 31), (0x10371FD0, 16)):
            cpu.mem_write(p, take(size))
        put(net+13280, (i//2) % 2)
        put(scene+416, song)
        put(scene+420, diff)
        put(scene+520, 2 if i % 2 else -1)
        put(scene+524, i+25 if i % 2 else -1)
        put(stages+10684, stage)
        row = stages+4+1780*(stage if stage < 6 else 0)
        cpu.mem_write(row, bytes(1780))
        put(row+1776, stage if stage < 6 else 0)
        if stage:
            put(stages+4+1780*(stage-1)+1500, i+100)
        display = []
        put(stack, end)
        put(stack+4, 0)
        cpu.reg_write(SP, stack)
        cpu.reg_write(CX, scene)
        cpu.reg_write(BP, 0)
        cpu.reg_write(CW, 0x37F)
        try:
            cpu.emu_start(0x100E3BD0, end, count=100000)
        except Exception as exc:
            raise ValueError(f"Stage fault at {cpu.reg_read(IP):08x}, trial {trial}") from exc
        if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+8:
            raise ValueError(f"Stage stopped at {cpu.reg_read(IP):08x}")
        if display != [16, 1000, 15]:
            raise ValueError(f"Unexpected display calls {display}")
        levels.add(word(row+1176))
        for label, addr, length in (("stage", row, 1780), ("config", config, 232),
                                    ("setup", 0x1247C580, 280), ("random", 0x10371FD0, 16)):
            actual = take(length)
            expected = bytes(cpu.mem_read(addr, length))
            if actual != expected:
                delta = [(k, a, b) for k, (a, b) in enumerate(zip(actual, expected)) if a != b]
                raise ValueError(f"{trial} {label} {len(delta)} changed bytes (offset, native, original) {delta[:12]}")
    if native.read(1):
        raise ValueError("Trailing fixture data")
    print("PASS", len(samples), "original stage handoffs, opponent indices", sorted(levels))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    samples = list(cases())
    request = "".join(" ".join(map(str, row))+"\n" for row in samples).encode()
    result = subprocess.check_output([str(args.data.resolve()), "--battle-stages", str(args.module)], input=request)
    compare(pefile.PE(data=raw, fast_load=True).get_memory_mapped_image(), io.BytesIO(result), samples)


if __name__ == "__main__":
    main()

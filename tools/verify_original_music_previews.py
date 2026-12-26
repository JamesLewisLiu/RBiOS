"""Compare original 1011D4C0 and 1006BCE0 preview clocks without audio I/O.

A controlled five-tick worker supplies the busy and decode result fields.
The mounted --tutorial regression separately exercises the native AVS
worker, original preview files, decoder and stream-zero render callback.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP,
)
from verify_original_guest import DIGEST


def trace(image, case):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    owner, audio, stack, end = 0x20000000, 0x20001000, 0x20070000, 0x20080000
    cpu.mem_map(owner, 0x90000)

    def put(p, value):
        cpu.mem_write(p, struct.pack("<I", value & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    put(0x10A71F9C, audio)
    put(audio+329460, 1)
    put(owner+4, -1)
    put(owner+20, int(case != 4))
    bank = candidate = ready = playing = requests = starts = 0

    def hook(u, pc, size, unused):
        nonlocal bank, candidate, ready, playing, requests, starts
        sp = u.reg_read(SP)
        ret, a, b, c = (word(sp+4*i) for i in range(4))
        pop = result = 0
        if pc == 0x1008DA90:
            candidate = word(a)+1
            result, pop = a, 4
        elif pc == 0x1006ADF0:
            put(0x124789B4, 1)
            put(0x124789B8, 0)
        elif pc == 0x10050B20:
            result = int(bool(playing))
        elif pc == 0x100522F0:
            if a != 0:
                raise ValueError("Unexpected preview stop slot")
            playing = 0
            pop = 4
        elif pc == 0x1006BA30:
            if not candidate or not a:
                raise ValueError("Unexpected preview request")
            requests += 1
            bank = candidate
            ready = tick+5
            put(0x12477EAC, 1)
        elif pc == 0x10053320:
            if (a, b, c) != (audio, 0, 50):
                raise ValueError("Unexpected preview start parameters")
            playing = bank
            starts += 1
            pop = 12
        else:
            raise ValueError(hex(pc))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    for pc in (0x1008DA90, 0x1006ADF0, 0x10050B20, 0x100522F0, 0x1006BA30, 0x10053320):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    rows = []
    for tick in range(620 if case == 3 else 56):
        if ready and tick == ready:
            put(0x12477EAC, 0)
            put(0x124789B0, int(case == 2 and bank == 43))
        song = 42 if tick in (0, 17, 601) else None
        if case == 1 and tick in (10, 12):
            song = 67 if tick == 10 else 322
        if case < 3 and tick == 28:
            song = 852
        if song is not None and word(owner+4) != song:
            put(owner, 0x101B4198+556*song)
            put(owner+8, 1)
        for pc in (0x1011D4C0, 0x1006BCE0):
            put(stack, end)
            cpu.reg_write(SP, stack)
            cpu.reg_write(SI, owner)
            cpu.emu_start(pc, end, count=2000)
            if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+4:
                raise ValueError(f"Preview stopped at {cpu.reg_read(IP):08x}")
        pending = word(word(owner))+1 if word(owner) else 0
        row = [case, tick, pending]+[word(owner+i) for i in (4, 8, 12, 16)]
        row.extend([(word(owner+20)>>8)&255, bank if word(0x124789AC) else 0,
                    playing, requests, starts])
        rows.append(" ".join(map(str, row)))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("processes", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    expected = [row for case in range(5) for row in trace(image, case)]
    actual = subprocess.check_output([str(args.processes.resolve()), "--music-previews"], text=True).splitlines()
    if len(expected) != len(actual):
        raise ValueError((len(expected), len(actual)))
    for i, (a, b) in enumerate(zip(expected, actual)):
        if a != b:
            raise ValueError(f"Preview {i}: original {a}, native {b}")
    print("PASS", len(actual), "preview ticks across replacement, suppression, failure, expiry and disabled cases")


if __name__ == "__main__":
    main()

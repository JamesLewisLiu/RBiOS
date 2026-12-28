"""Compare the effect mixer with offline x86 control routines using synthetic voices."""

from pathlib import Path
import hashlib
import struct
import subprocess
import sys
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)
from verify_original_guest import DIGEST


def main():
    raw = (Path(sys.argv[1]) / "modules/reflecbeat.dll").read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(
        0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    )
    lib, stack, end = 0x20000000, 0x20080000, 0x20081000
    u.mem_map(lib, 0x90000)

    def put(addr, value):
        u.mem_write(addr, struct.pack("<I", value))

    def word(addr):
        return int.from_bytes(u.mem_read(addr, 4), "little")

    put(0x1250D708, 1)
    put(0x10A71F9C, lib)
    put(lib + 131728 + 4 * 189, lib + 128)
    put(lib + 329460, lib + 256)
    rows = 0x12477EB0
    for i in range(234):
        put(rows + 12 * i + 8, 0xFFFF)
    playing, stream = False, False
    values = [127] * 80

    def stub(cpu, pc, size, args):
        nonlocal playing
        sp = cpu.reg_read(SP)
        result = 0
        if pc == 0x1004FD70:
            result = int(playing)
        elif pc == 0x10050B20:
            result = int(stream)
        elif pc == 0x10051960:
            result = 1
        elif pc == 0x1006B150:
            playing = False
        elif pc == 0x10051CF0:
            slot, variant = divmod(cpu.reg_read(AX) - 8192, 80)
            if slot == 189:
                values[variant] = cpu.reg_read(CX) & 65535
        cpu.reg_write(AX, result)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + (8 if pc == 0x10051960 else 4))

    for pc in (0x1004FD70, 0x10050B20, 0x10051960, 0x1006B150, 0x10051CF0):
        u.hook_add(UC_HOOK_CODE, stub, begin=pc, end=pc)

    def run(address, ms=0):
        put(stack, end)
        put(stack + 4, ms)
        u.reg_write(SP, stack)
        u.reg_write(CX, 8192 + 189 * 80)
        u.emu_start(address, end, count=40000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4

    expected = []
    for tick in range(93):
        if tick in (1, 62, 88):
            playing = True
        if tick == 91:
            playing = False
        stream = 2 <= tick < 14
        if tick in (29, 63, 89):
            run(0x1006AE70, 498)
        if tick == 65:
            run(0x1006AE70, 1000)
        if tick == 67:
            run(0x1006AE70, 166)
        run(0x1006B4A0)
        run(0x1006B220)
        assert len(set(values)) == 1
        expected.append(
            [tick, *[word(rows + 12 * 189 + i) for i in (0, 4, 8)], values[0]]
        )
    curve = " ".join(map(str, u.mem_read(0x102AEE08, 128)))
    output = subprocess.check_output(
        [sys.argv[2], "--mix-trace"], text=True, input=curve
    )
    actual = [list(map(int, line.split())) for line in output.splitlines()]
    assert len(actual) == len(expected)
    for a, b in zip(actual, expected):
        assert a == b, (a, b)
    print(
        "PASS 93 original mixer frames, 80 variations, stream overlap, fade replacement and interruption"
    )


if __name__ == "__main__":
    main()

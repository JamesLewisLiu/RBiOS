"""Compare the original card lookup, experience and writeback on guest records."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_EDI, UC_X86_REG_ESP,
                               UC_X86_REG_EIP, UC_X86_REG_EBP, UC_X86_REG_ESI)
from verify_original_guest import DIGEST


def verify(module, native):
    raw = Path(module).read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
    u.mem_map(0x20000000, 0x10000)
    owner, row, scene, stack, end = [0x20000000 + i*4096 for i in (1, 2, 3, 8, 12)]

    def put(p, *values):
        u.mem_write(p, struct.pack(f"<{len(values)}I", *values))

    cases = [(card, level, xp, score, diff, layout)
             for card in (31, 86)
             for level, xp, score in [(0, 0, 0), (0, 0, 999), (0, 0, 1000), (0, 0, 9999),
                                      (3, 4000, 831), (8, 12800, 501), (9, 13000, 9999)]
             for diff in range(4) for layout in range(4)]
    inputs = "".join(" ".join(map(str, case)) + "\n" for case in cases)
    actual = subprocess.check_output([native, "--result-character", module], input=inputs.encode())
    assert len(actual) == 1377*len(cases)
    put(0x10a710c0, owner)
    for n, (card, level, xp, score, diff, layout) in enumerate(cases):
        for i in range(86):
            slot = owner+4+16*i
            put(slot, 55 if layout == 2 else 0xffffffff, 0, 0, 0)
            if (layout == 1 and i == 85) or (layout == 3 and i in (4, 55)):
                put(slot, card, level, xp+i, 0x12345600)
        u.mem_write(stack, bytes(256))
        put(stack, end, card)
        u.reg_write(UC_X86_REG_EAX, stack+0x70)
        u.reg_write(UC_X86_REG_EDI, owner)
        u.reg_write(UC_X86_REG_ESP, stack)
        u.emu_start(0x10089b40, end, count=10000)
        assert u.reg_read(UC_X86_REG_EIP) == end
        put(row+1468, score)
        put(stack+0x4c, diff)
        put(scene+393, 0)
        u.reg_write(UC_X86_REG_ESI, row)
        u.reg_write(UC_X86_REG_EBP, scene)
        u.reg_write(UC_X86_REG_ESP, stack)
        u.emu_start(0x100c3265, 0x100c3323, count=10000)
        assert u.reg_read(UC_X86_REG_EIP) == 0x100c3323
        expected = u.mem_read(owner+4, 1376) + u.mem_read(scene+393, 1)
        assert expected == actual[n*1377:(n+1)*1377], cases[n]
    print(f"PASS {len(cases)} character owner and level flag comparisons")


if __name__ == "__main__":
    verify(*sys.argv[1:])

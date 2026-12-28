"""Check the original unfiltered result layer descriptors before the factory call."""

import subprocess
import sys, struct, hashlib, pefile
from pathlib import Path
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_EBP,
    UC_X86_REG_ESI,
    UC_X86_REG_EDI,
    UC_X86_REG_ESP,
    UC_X86_REG_EIP,
)
from verify_original_guest import DIGEST

raw = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(raw).hexdigest() == DIGEST
u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(0x10000000, 0x3000000)
u.mem_write(0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image())
stack = 0x20001000
u.mem_map(0x20000000, 0x10000)
u.reg_write(UC_X86_REG_ESP, stack)
u.reg_write(UC_X86_REG_EBP, stack + 0x2000)
u.reg_write(UC_X86_REG_ESI, stack + 0x4000)
u.reg_write(UC_X86_REG_EDI, 1)
u.emu_start(0x100C348A, 0x100C392E, count=2500)
assert u.reg_read(UC_X86_REG_EIP) == 0x100C392E
expected = []
for i in range(25):
    p, name, z, play, visible = struct.unpack(
        "<4IB", u.mem_read(stack + 244 + i * 20, 17)
    )
    name = bytes(u.mem_read(name, 80)).split(b"\0")[0].decode()
    expected.append(f"{p} {name} {z} {play} {visible}")
actual = subprocess.check_output(
    [sys.argv[2], "--result-movies"], text=True
).splitlines()
assert actual == expected, (actual, expected)
print("PASS 25 original result movie descriptors")

# 100BD593 starts after the stack alignment and exception prologue.
from unicorn.x86_const import UC_X86_REG_ECX

u.reg_write(UC_X86_REG_ECX, stack + 0x2000)
u.reg_write(UC_X86_REG_ESP, stack)
u.emu_start(0x100BD593, 0x100BD72F, count=2000)
assert u.reg_read(UC_X86_REG_EIP) == 0x100BD72F
owner, table, count, base = struct.unpack(
    "<4I", u.mem_read(u.reg_read(UC_X86_REG_ESP), 16)
)
assert owner == stack + 0x2000 + 176 and count == 10 and not base
expected = []
for i in range(count):
    p, name, level, play, visible = struct.unpack(
        "<4IB", u.mem_read(table + 20 * i, 17)
    )
    symbol = bytes(u.mem_read(name, 80)).split(b"\0")[0].decode()
    expected.append(f"{p} {symbol} {level} {play} {visible}")
actual = subprocess.check_output(
    [sys.argv[2], "--card-out-movies"], text=True
).splitlines()
assert actual == expected, (actual, expected)
print("PASS 10 original card-out descriptors")

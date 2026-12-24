"""Compare the mode-six initial gauge attachment order with 10150ED0.
Only the side-one, white, zero-score case is covered. The isolated
allocator assigns movie IDs 42..45 after the four active top chips.
"""

from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX,
    UC_X86_REG_ECX,
    UC_X86_REG_ESP,
    UC_X86_REG_EIP,
)
import hashlib, struct, subprocess, sys
from pathlib import Path
import pefile
from verify_original_guest import DIGEST

module = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(module).hexdigest() != DIGEST:
    raise ValueError("Unexpected module")
pe = pefile.PE(data=module, fast_load=True)
u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(0, 0x1000)
u.mem_map(0x10000000, 0x3000000)
u.mem_write(0x10000000, pe.get_memory_mapped_image())
u.mem_map(0x20000000, 0x400000)
D = 0x20000000
S = D + 0x3F0000


def w(a, v):
    u.mem_write(a, struct.pack("<I", v))


def r(a):
    return int.from_bytes(u.mem_read(a, 4), "little")


def st(a):
    return bytes(u.mem_read(a, 64)).split(b"\0")[0].decode() if a else ""


def reg(i):
    return u.reg_read(i)


def setr(i, v):
    u.reg_write(i, v)


A = UC_X86_REG_EAX
C = UC_X86_REG_ECX
P = UC_X86_REG_ESP


F = D + 0x5000
M = D + 0x10000
v = D + 0x20000
w(D + 24, 1)
w(0x10A71058, D)
w(0x12479298, M)
w(M + 0xA0, M + 0x400)
w(M + 0xA4, 6)
w(M + 0x400, 1)
w(0x12479290, M + 0x800)
w(M + 0x80C, M + 0x1000)
w(M + 0x814, M + 0x2000)
w(M + 0x1054, 93)
w(M + 0x1058, 58)
w(F, 0x1028E3FC)
w(F + 0x5C, M + 0x900)
w(M + 0x904, M + 0x900)
heap = D + 0x30000
events = []


# Replace allocation, lists, the AFP API and wide formatting. Capture
# parent, path and source at the original virtual method boundaries.
def hook(u, a, n, x):
    global heap
    sp = reg(P)
    arg = lambda i: r(sp + 4 * i)

    def ret(k=0):
        setr(UC_X86_REG_EIP, r(sp))
        setr(P, sp + 4 + k)

    if a == 0x10066D20:
        w(arg(1), v)
        w(arg(1) + 4, 4)
        for j in range(4):
            w(v + 4 * j, 42 + j)
        ret(16)
    elif a == 0x1002F35D:
        setr(A, heap)
        heap += arg(1) + 16
        ret()
    elif a == 0x100044D0:
        w(heap + 4, M + 0x900)
        setr(A, heap)
        heap += 16
        ret(12)
    elif a == 0x10004510:
        ret(0)
    elif a == 0x100744D0:
        events.append(("movie", r(arg(1)), st(r(arg(1) + 4)), r(arg(1) + 8)))
        ret(4)
    elif a == 0x100749E0:
        events.append(("clear", arg(1), st(arg(2)), arg(3)))
        ret(28)
    elif a == 0x10074920:
        ret(4)
    elif a == 0x10029920:
        setr(A, 0)
        ret(4)
    elif a == 0x10073FD0:
        events.append(("jr", arg(1), st(arg(2)), st(r(arg(3) + 4))))
        ret(36)
    elif a == 0x10070FA0:
        events.append(("part", r(arg(1)), st(r(arg(1) + 4)), st(r(arg(1) + 8))))
        ret(4)
    elif a == r(0x10293C64 + 0x48):
        events[-1] = (*events[-1][:3], st(arg(2)) % arg(3))
        ret()
    elif a == 0x10033A90:
        ret()
    elif a == 0x10033B80:
        setr(A, 0)
        ret()


u.hook_add(UC_HOOK_CODE, hook)
setr(C, F)
setr(P, S)
w(S, 0x101543D3)
u.emu_start(0x10150ED0, 0x101543D3, count=30000)
if reg(UC_X86_REG_EIP) != 0x101543D3 or len(events) != 45:
    raise RuntimeError("Incomplete original trace")
actual = subprocess.check_output(
    [sys.argv[2], "--tutorial-gauges"], text=True
).splitlines()
if len(actual) != len(events):
    raise RuntimeError("Gauge count mismatch")
for idx, (event, row) in enumerate(zip(events, actual)):
    if " ".join(map(str, event)) != row:
        raise RuntimeError(f"Gauge {idx}: {event} vs {row}")
print("PASS 45 tutorial gauge bindings")

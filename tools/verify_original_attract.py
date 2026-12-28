"""Compare the isolated EA3 status query and scene-4 child selection."""

from pathlib import Path
import hashlib
import itertools
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)
from verify_original_guest import DIGEST

EA3 = "12341ec08d67fc62adec8098dd3f439553f3eb9a1998a41c1fbeaf10d1ec82ae"
BASE, STACK, END = 0x20000000, 0x20010000, 0x20011000


class Image:
    def __init__(self, path, digest):
        raw = path.read_bytes()
        assert hashlib.sha256(raw).hexdigest() == digest
        self.u = Uc(UC_ARCH_X86, UC_MODE_32)
        self.u.mem_map(0x10000000, 0x3000000)
        self.u.mem_write(
            0x10000000, pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
        )
        self.u.mem_map(BASE, 0x20000)

    def put(self, addr, n):
        self.u.mem_write(addr, struct.pack("<I", n & 0xFFFFFFFF))

    def word(self, addr):
        return int.from_bytes(self.u.mem_read(addr, 4), "little")

    def stub(self, addr, func):
        def hook(cpu, pc, size, data):
            sp = cpu.reg_read(SP)
            cpu.reg_write(AX, func(sp) & 0xFFFFFFFF)
            cpu.reg_write(IP, self.word(sp))
            cpu.reg_write(SP, sp + 4)

        self.u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def run(self, addr):
        self.put(STACK, END)
        self.u.reg_write(SP, STACK)
        self.u.emu_start(addr, END, count=800)
        assert self.u.reg_read(IP) == END and self.u.reg_read(SP) == STACK + 4
        return self.u.reg_read(AX)


def main():
    root = Path(sys.argv[1]) / "modules"
    ea = Image(root / "libavs-win32-ea3.dll", EA3)
    game = Image(root / "reflecbeat.dll", DIGEST)
    ea.stub(0x100094C0, lambda sp: BASE)
    for addr in (0x1003B8E8, 0x1003B8EE):
        ea.stub(addr, lambda sp: 0)
    game.put(0x12477E60, BASE)
    game.put(0x10A71078, BASE + 512)
    game.put(0x10189530, END + 16)
    game.put(0x10189528, END + 32)

    def service(sp):
        nonlocal polls
        polls += 1
        return status

    def credits(sp):
        nonlocal queries
        queries += 1
        assert game.word(sp + 4) == 3 and game.word(sp + 16) == 4
        assert bytes(game.u.mem_read(game.word(sp + 8), 12)) == b"/coin/start\0"
        game.put(game.word(sp + 12), coins)
        return -1 if coins < 0 else 0

    game.stub(END + 16, service)
    game.stub(END + 32, credits)
    inputs, expected = [], []

    def check(fields):
        nonlocal polls, queries, coins, status
        (
            events,
            aps,
            flags,
            phase,
            reason,
            live,
            mode,
            region,
            route,
            owner,
            code,
            event,
            free,
            coins,
        ) = fields
        ea.put(BASE + 140, BASE + 256 if events else 0)
        ea.put(BASE + 152, BASE + 768 if aps else 0)
        ea.put(BASE + 256 + 344, (flags & 1) + ((flags >> 1) << 8))
        ea.put(0x10056280, phase)
        ea.put(0x10056284, reason)
        ea.put(0x1005628C, live)
        status = ea.run(0x1000A8C0)
        if status == 0xFFFFFFFF:
            status = -1
        game.put(0x102AEDC8, mode)
        game.put(0x12478FF0, region)
        game.put(0x12477DD1, route)
        game.put(BASE + 4, owner)
        game.put(BASE + 16, code)
        game.put(BASE + 516, event)
        game.put(BASE + 572, free)
        polls = queries = 0
        notice = game.run(0x100A5DF0) & 255
        child = game.run(0x100EB740)
        inputs.append(" ".join(map(str, fields)))
        expected.append([status, notice, child, polls, queries])

    polls = queries = coins = status = 0
    for record in itertools.product(
        range(2), range(2), range(4), range(3), (0, 2002, 2015, 2017), range(4)
    ):
        check((*record, 0, 0, 0, 0, 0, 0, 0, 0))
    for record in itertools.product(
        (0, 3),
        (0, 2),
        range(2),
        (0, 3),
        (0, 2013, 2014, 2015, 2016),
        (0, 1, 2),
        (0, 1),
        (-1, 0, 1),
    ):
        check((1, 1, 0, 2, 0, 3, *record))
    output = subprocess.check_output(
        [sys.argv[2], "--attract"], input="\n".join(inputs) + "\n", text=True
    )
    actual = [list(map(int, line.split())) for line in output.splitlines()]
    assert len(actual) == len(expected)
    for row, a, b in zip(inputs, actual, expected):
        assert a == b, (row, a, b)
    print(
        f"PASS {len(expected)} EA3 status, notice and attract selections including call counts"
    )


if __name__ == "__main__":
    main()

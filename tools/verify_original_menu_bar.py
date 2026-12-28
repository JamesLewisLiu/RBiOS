"""Compare native menu metadata, timer state, digits and cues with local PE code."""

from pathlib import Path
import itertools
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)

from verify_original_attract import Image, BASE, END, STACK
from verify_original_guest import DIGEST


def main():
    path = Path(sys.argv[1]) / "modules/reflecbeat.dll"
    game = Image(path, DIGEST)
    u, put, word = game.u, game.put, game.word
    timer, cabinet, params, table = [BASE + offset for offset in (0, 512, 1024, 1536)]
    put(0x10A71078, cabinet)
    put(timer + 4, 1)
    put(timer + 28, 1)
    for i in range(2):
        put(timer + 32 + 4 * i, BASE + 2048 + 4 * i)
        put(BASE + 2048 + 4 * i, table)
    put(table + 68, END + 16)

    def key(addr):
        return bytes(u.mem_read(word(addr), 64)).split(b"\0")[0].decode("ascii")

    def digit(cpu, pc, size, data):
        sp = cpu.reg_read(SP)
        index, remainder = divmod(word(sp + 4) - timer - 40, 32)
        assert not remainder and 0 <= index <= 9
        assert cpu.reg_read(CX) == BASE + 2048 + 4 * len(digits)
        digits.append(index)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 8)

    def sound(sp):
        assert u.reg_read(AX) == 0x5D90 and word(sp + 4) == 50
        cues.append(1)
        return 0

    game.stub(0x1006BC80, sound)
    u.hook_add(UC_HOOK_CODE, digit, begin=END + 16, end=END + 16)
    expected = []
    for index in range(25):
        address = 0x10286508 + 24 * index
        expected.append(
            " ".join(
                [
                    "row",
                    key(0x1036C3E4 + word(address) * 4),
                    *[str(word(address + k)) for k in range(4, 24, 4)],
                ]
            )
        )
    for index in range(5):
        expected.append("round " + key(0x1036C414 + index * 4))
    requests = []
    boundaries = [
        -1,
        0,
        1,
        59,
        60,
        61,
        62,
        119,
        120,
        121,
        599,
        600,
        601,
        602,
        660,
        661,
        1799,
        4199,
        5940,
        6600,
    ]
    for index, event, enabled in itertools.product(range(25), range(2), range(2)):
        address = 0x10286508 + 24 * index
        put(cabinet + 4, event)
        put(params, word(address + 8))
        put(params + 4, 10 if word(address + 20) else 0)
        put(params + 8, 0)
        put(STACK, END)
        put(STACK + 4, params)
        u.reg_write(SP, STACK)
        u.reg_write(CX, timer)
        u.emu_start(0x1013A1E0, END, count=100)
        assert u.reg_read(IP) == END and u.reg_read(SP) == STACK + 8
        initial = word(timer + 24)
        u.mem_write(timer + 5, bytes([enabled]))
        for remaining in boundaries:
            put(timer + 24, remaining)
            digits, cues = [], []
            u.reg_write(CX, timer)
            game.run(0x1013A450)
            value = word(timer + 24)
            if value >= 2**31:
                value -= 2**32
            expected.append(f"{initial} {value} {len(cues)} {digits[1]} {digits[0]}")
            requests.append(f"{index} {event} {enabled} {remaining}")
    actual = subprocess.check_output(
        [sys.argv[2], "--menu-control", path],
        input="\n".join(requests) + "\n",
        text=True,
    ).splitlines()
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (a, b) in enumerate(zip(actual, expected)):
        assert a == b, (i, a, b)
    print(
        f"PASS 25 menu rows, 5 round textures and {len(requests)} original timer, digit and cue cases"
    )


if __name__ == "__main__":
    main()

"""Compare shop closing and cabinet coin input against isolated original callbacks."""

from pathlib import Path
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EDX as DX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)
from verify_original_attract import Image, BASE, END, STACK
from verify_original_guest import DIGEST


def main():
    game = Image(Path(sys.argv[1]) / "modules/reflecbeat.dll", DIGEST)
    u, put, word = game.u, game.put, game.word
    watch, cabinet, coin, switches, driver = [BASE + 256 * i for i in range(5)]
    put(0x10A71078, cabinet)
    put(0x10A74354, coin)
    put(0x10A74358, switches)
    put(0x12479034, driver)
    put(0x10A71F9C, BASE + 2048)
    put(0x12477DCA, 1)
    put(0x10189708, END + 16)
    put(0x101896F0, END + 32)
    put(0x10189358, END + 48)
    put(0x10189360, END + 64)
    put(0x10189550, END + 80)
    game.stub(0x100A6DD0, lambda _: watch)
    game.stub(0x100946F0, lambda _: 0)

    def clock(sp):
        assert not word(sp + 4)
        value = now * 1000
        u.reg_write(DX, value >> 32)
        return value

    game.stub(END + 16, clock)

    def calendar(sp):
        dst = word(sp + 4)
        hour, rem = divmod(word(sp + 8) % 86400, 3600)
        minute, second = divmod(rem, 60)
        u.mem_write(dst + 8, bytes([second, minute, hour]))
        return 0

    game.stub(END + 32, calendar)
    game.stub(END + 48, lambda _: 0)
    game.stub(END + 64, lambda _: 0)

    def event(sp):
        nonlocal slots, service
        assert word(sp + 4) == 1
        path = bytes(u.mem_read(word(sp + 8), 20)).split(b"\0")[0]
        if path == b"/coin/service":
            service += 1
        else:
            assert path == b"/coin/slot1"
            slots += 1
        return 0

    game.stub(END + 80, event)

    def cue(cpu, pc, size, data):
        nonlocal sounds
        sp = cpu.reg_read(SP)
        assert cpu.reg_read(AX) == 0 and word(sp + 4) == 0
        sounds += 1
        cpu.reg_write(AX, 234)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 8)

    u.hook_add(UC_HOOK_CODE, cue, begin=0x100539B0, end=0x100539B0)
    requests = []
    expected = []
    # Include opening after midnight, exact close, offset subtraction,
    # 32-bit clock wrap and the TEST inhibit on the ten-minute boundary.
    cases = [
        (0, 0, 60),
        (86399, 0, 30),
        (1, 0, 0),
        (0, 32400, 540),
        (82800, 32400, 600),
        (0xFFFFFFF0, 0, 400),
        (70000, (-18000) & 0xFFFFFFFF, 900),
    ]
    for start, offset, minutes in cases:
        for on, testing in ((0, 0), (1, 0), (1, 1)):
            for ratio in range(13):
                slots = service = sounds = 0
                u.mem_write(coin, bytes(40))
                put(coin + 4, 1)
                put(driver + 4, 0)
                put(driver + 28, 1)
                put(watch + 8, 1)
                put(cabinet + 40, on)
                put(cabinet + 44, minutes)
                put(cabinet + 56, offset)
                put(cabinet + 64, ratio)
                now = start
                game.run(0x100A7040)
                u.mem_write(watch + 11, bytes([testing]))
                put(STACK + 4, 1)
                game.run(0x100ED580)
                deadline = word(watch + 16)
                frames = [(start, 1, int(i % 3 == 1)) for i in range(12)]
                frames.extend(
                    ((deadline - offset - left) & 0xFFFFFFFF, 1, 1)
                    for left in (1801, 1800, 601, 600, 599, 1, 0, -1)
                )
                requests.append(
                    f"{start} {offset} {minutes} {on} {testing} {ratio} {len(frames)}"
                )
                for now, pulse, press in frames:
                    requests.append(f"{now} {pulse} {press}")
                    if pulse and not word(driver + 28):
                        put(driver + 4, word(driver + 4) + 1)
                    put(switches + 8, 0x8000 if press else 0)
                    u.reg_write(CX, coin)
                    game.run(0x1005D160)
                    game.run(0x101695D0)
                    expected.append(
                        [
                            deadline,
                            word(watch + 12),
                            word(driver + 28),
                            slots,
                            service,
                            sounds,
                            *[u.mem_read(coin + off, 1)[0] for off in (12, 38, 36)],
                            *[word(coin + off) for off in (8, 20, 24, 28, 32)],
                        ]
                    )
    output = subprocess.check_output(
        [sys.argv[2], "--operating-hours"], input="\n".join(requests) + "\n", text=True
    )
    actual = [list(map(int, line.split())) for line in output.splitlines()]
    assert len(actual) == len(expected)
    for i, (a, b) in enumerate(zip(actual, expected)):
        assert a == b, (i, a, b)
    print(
        f"PASS {len(actual)} shop-clock, SERVICE edge, coin, conversion and sound frames"
    )


if __name__ == "__main__":
    main()

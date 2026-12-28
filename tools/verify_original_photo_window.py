"""Compare CPhotoWindow controls against isolated local routines, without capture or network I/O."""

from pathlib import Path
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
    game = Image(Path(sys.argv[1]) / "modules/reflecbeat.dll", DIGEST)
    u, word, put = game.u, game.word, game.put
    window, phase, account, player = [BASE + 512 * i for i in range(4)]
    put(0x10A71054, phase)
    put(0x10A7105C, account)
    put(0x10A71068, player)
    put(0x10A71F9C, BASE + 2048)
    put(window, 0x1028D6DC)
    put(window + 192, 0x102772EA)
    put(0x10189730, END + 16)

    def cue(cpu, pc, size, args):
        nonlocal sound
        sp = cpu.reg_read(SP)
        sound = cpu.reg_read(AX)
        assert word(sp + 4) == 0
        cpu.reg_write(AX, 1)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 8)

    def format_text(sp):
        assert word(sp + 8) == 256 and word(sp + 16) == word(window + 192)
        return 0

    def draw(sp):
        nonlocal labels
        assert [word(sp + 4 * i) for i in (1, 2, 3)] == [990, 1262, 6]
        labels += 1
        return 0

    def call(addr, arg=None):
        put(STACK, END)
        if arg is not None:
            put(STACK + 4, arg)
        u.reg_write(SP, STACK)
        u.reg_write(CX, window)
        u.reg_write(AX, window)
        u.emu_start(addr, END, count=1000)
        assert u.reg_read(IP) == END and u.reg_read(SP) == STACK + (
            8 if arg is not None else 4
        )
        return u.reg_read(AX)

    game.stub(END + 16, format_text)
    game.stub(0x100767B0, draw)
    u.hook_add(UC_HOOK_CODE, cue, begin=0x100539B0, end=0x100539B0)
    call(0x10165FB0, 11)
    assert word(window + 16) == 11
    samples = []
    # Initial guest, disabled feature, foreign region, depleted allowance.
    for flags, region, count in (
        (3, 0, 2),
        (6, 0, 2),
        (7, 1, 2),
        (7, 0, 0),
        (7, 0, -1),
        (5, 0, 2),
    ):
        samples.extend((op, flags, region, count) for op in [1, 0, 2, 6, 0])
    # Exercise a single edge, re-press on the cooldown boundary, provider
    # failure, success notice, timeout, early detach and duplicate events.
    for outcome, hold in [(4, 2), (5, 62), (0, 605), (6, 3)]:
        ops = (
            [1, 0, 2, 2]
            + [0] * 29
            + [2, 3]
            + [0] * hold
            + [outcome]
            + [0] * 124
            + [6, 0]
        )
        samples.extend((op, 7, 0, 3) for op in ops)
    samples.extend(
        [
            (1, 7, 0, 1),
            (0, 7, 0, 1),
            (2, 5, 0, 1),
            (0, 7, 0, 1),
            (6, 7, 0, 1),
            (0, 7, 0, 1),
        ]
    )
    rows = []
    for action, flags, region, count in samples:
        sound = labels = 0
        put(phase + 196, int(bool(flags & 1)))
        put(phase + 208, int(bool(flags & 2)))
        put(account + 24, int(bool(flags & 4)))
        put(player + 224, count)
        put(0x12478FF0, region)
        if action in (1, 2, 3, 6):
            call({1: 0x10166170, 2: 0x10165EA0, 3: 0x10166140, 6: 0x10165F70}[action])
        elif action in (4, 5):
            call(0x10166230, action - 4)
        call(0x10165EE0)
        call(0x10166270)
        rows.append(
            [
                sound,
                call(0x10165EC0),
                call(0x10165E90) & 255,
                *[word(window + i) for i in range(136, 196, 4)],
                labels,
            ]
        )
    output = subprocess.check_output(
        [sys.argv[2], "--photo-window"],
        input="".join(" ".join(map(str, s)) + "\n" for s in samples),
        text=True,
    )
    actual = [list(map(int, line.split())) for line in output.splitlines()]
    assert len(actual) == len(rows)
    for tick, (a, b) in enumerate(zip(actual, rows)):
        assert a == b, (tick, samples[tick], a, b)
    print(
        f"PASS {len(rows)} original photo window ticks, gates, cooldown, label keys, cues and timeout"
    )


if __name__ == "__main__":
    main()

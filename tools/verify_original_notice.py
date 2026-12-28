"""Replay mounted service-notice traces through the supplied scene callbacks."""

from pathlib import Path
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)

from verify_original_attract import Image, BASE, END
from verify_original_guest import DIGEST


def compare(root, trace):
    game = Image(root / "modules/reflecbeat.dll", DIGEST)
    u = game.u
    put, word = game.put, game.word
    scene, record, error = BASE, BASE + 2048, BASE + 4096
    put(scene, scene + 512)
    put(scene + 512 + 44, END + 32)
    put(scene + 72, scene + 768)
    put(scene + 768 + 16, END + 48)
    put(scene + 168, scene)
    put(scene + 176, 0x100C66B0)
    put(scene + 216, 256)
    put(0x12477E60, record)
    put(0x12477DD1, 0)
    put(0x10189530, END + 16)
    put(0x12479858, error)
    put(error + 56, END + 64)
    put(error + 60, 0x100F4EA0)
    row = 0
    opacity = 0
    status = 2
    returned = []
    game.stub(END + 16, lambda _: status)
    game.stub(END + 48, lambda _: 0)

    def hook(cpu, pc, size, args):
        nonlocal row, opacity
        sp = cpu.reg_read(SP)
        if pc == END + 32:
            returned.append(word(sp + 4))
        elif pc == END + 64:
            opacity = word(sp + 4)
        else:
            selected = word(sp + 4)
            if 1 <= selected <= 29:
                row = selected
            assert word(sp + 8) == word(record + 20)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + (12 if pc == 0x100F4CF0 else 8))

    for pc in (END + 32, END + 64, 0x100F4CF0):
        u.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    previous = 0
    for tick, status, code, detail, *actual in trace:
        assert not previous or tick == previous + 1
        put(record + 16, code)
        put(record + 20, detail)
        while previous < tick:
            u.reg_write(SI, scene + 168)
            game.run(0x1000DEC0)
            previous += 1
        # Background task admission is host-scheduled. Replay at the
        # observed frame number and intercept only the graphics providers.
        put(scene + 52, tick)
        u.reg_write(CX, scene)
        game.run(0x100C6770)
        expected = [word(scene + off) for off in (96, 176, 200, 220, 224)] + [row]
        assert actual == expected and actual[0] == opacity, (
            tick,
            actual,
            expected,
            opacity,
        )
    assert returned == ([] if code == 2014 else [0]), returned
    assert len(trace) >= 150
    print(
        f"PASS {len(trace)} service notice draws, callback clocks, row choice and opacity"
    )


def main():
    root = Path(sys.argv[1])
    for mode in ("--multi", "--multi-skip"):
        raw = subprocess.check_output([sys.argv[2], mode, root], text=True)
        trace = [
            list(map(int, line.split()[1:]))
            for line in raw.splitlines()
            if line.startswith("notice-frame ")
        ]
        compare(root, trace)


if __name__ == "__main__":
    main()

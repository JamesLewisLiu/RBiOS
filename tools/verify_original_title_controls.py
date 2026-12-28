"""Compare title pricing and fade math with the supplied game image."""

from pathlib import Path
import itertools
import subprocess
import sys

from unicorn.x86_const import UC_X86_REG_EAX as AX, UC_X86_REG_ESI as SI
from verify_original_attract import Image, BASE, END
from verify_original_guest import DIGEST


def compare(exe, mode, inputs, expected):
    data = "".join(" ".join(map(str, row)) + "\n" for row in inputs)
    actual = list(
        map(
            int,
            subprocess.check_output([exe, mode], text=True, input=data).splitlines(),
        )
    )
    assert len(actual) == len(expected)
    for row, a, b in zip(inputs, actual, expected):
        assert a == b, (row, a, b)
    print(f"PASS {len(inputs)} original {mode[2:]} cases")


def main():
    game = Image(Path(sys.argv[1]) / "modules/reflecbeat.dll", DIGEST)
    u, word, put = game.u, game.word, game.put
    put(0x10A71078, BASE)
    put(0x10189528, END + 16)

    def query(sp):
        assert word(sp + 16) == 4
        assert bytes(u.mem_read(word(sp + 8), 12)) == b"/coin/slot1\0"
        key = word(sp + 4)
        assert key in (1, 2)
        value = credits if key == 2 else partial
        if value < 0:
            return value
        put(word(sp + 12), value)
        return 4

    game.stub(END + 16, query)
    inputs, expected = [], []
    for row in itertools.product(
        (0, 1, 2, 5, 9, 10, 255),
        range(14),
        (-1, 0, 1, 2, 5, 9, 10, 99),
        (-1, 0, 1, 3, 8),
        (0, 1),
        (0, 1),
    ):
        index, ratio, credits, partial, event, free = row
        put(BASE + 4, event)
        put(BASE + 60, free)
        put(BASE + 64, ratio)
        put(BASE + 68, index)
        u.reg_write(AX, 0)
        result = game.run(0x100AFDC0)
        inputs.append(row)
        expected.append(result if result < 2**31 else result - 2**32)
    compare(sys.argv[2], "--title-price", inputs, expected)
    inputs, expected = [], []
    controller = BASE + 512
    put(controller, controller)
    put(controller + 4, 0x10077490)
    put(controller + 28, 256)
    for mode, duration in itertools.product(
        (0, 1, 2, 3, 6, 7), (0, 1, 10, 15, 20, 30, 60)
    ):
        for tick in range(duration + 3):
            put(controller + 32, tick)
            put(controller + 52, duration)
            put(controller + 56, mode)
            u.reg_write(SI, controller)
            game.run(0x10008D60)
            inputs.append((mode, duration, tick))
            expected.append(word(controller + 64))
    compare(sys.argv[2], "--title-fade", inputs, expected)


if __name__ == "__main__":
    main()

"""Check process 70 against the supplied PE with offline coin providers."""

from pathlib import Path
import itertools
import subprocess
import sys

from verify_original_attract import Image, BASE, END
from verify_original_guest import DIGEST


def main():
    game = Image(Path(sys.argv[1]) / "modules/reflecbeat.dll", DIGEST)
    put, word = game.put, game.word
    put(0x10A71078, BASE)
    put(0x12477E90, BASE + 512)
    put(0x12476A02, 0)
    put(0x10189528, END + 16)
    put(0x101895A4, END + 32)
    game.stub(END + 32, lambda _: 2)

    def text(addr):
        return bytes(game.u.mem_read(addr, 64)).split(b"\0")[0].decode("ascii")

    def query(sp):
        selector = word(sp + 4)
        assert (
            selector in (1, 2)
            and text(word(sp + 8)) == "/coin/slot1"
            and word(sp + 16) == 4
        )
        queries.append(selector)
        value = credits if selector == 2 else coins
        if value < 0:
            return value
        put(word(sp + 12), value)
        return 0

    def format_line(sp):
        dest, size, pattern, args = [word(sp + 4 * i) for i in range(1, 5)]
        fmt = text(pattern)
        assert size == 64 and fmt in ("CREDIT: %d", "CREDIT: %d   COIN: %d / %d")

        def signed(w):
            return w if w < 2**31 else w - 2**32

        values = tuple(signed(word(args + 4 * i)) for i in range(fmt.count("%d")))
        encoded = (fmt % values).encode("ascii")
        assert len(encoded) < size
        game.u.mem_write(dest, encoded + b"\0")
        return len(encoded)

    def draw(sp):
        assert (word(sp + 4), word(sp + 8)) == (754, 1340)
        assert (word(BASE + 512), word(BASE + 516), word(BASE + 564)) == (5, 2, 8)
        drawn.append(text(word(sp + 12)))
        return 0

    game.stub(END + 16, query)
    game.stub(0x1002F9B6, format_line)
    game.stub(0x10076870, draw)
    rows = []
    expected = []
    for fields in itertools.product(
        (0, 1, 2, 3), range(2), range(2), range(14), (-1, 0, 23, 99, 100), (-1, 0, 2)
    ):
        mode, event, free, ratio, credits, coins = fields
        put(0x12476A04, mode)
        put(BASE + 4, event)
        put(BASE + 60, free)
        put(BASE + 64, ratio)
        queries, drawn = [], []
        game.run(0x10168560)
        assert queries in ([], [2, 1]) and len(drawn) <= 1
        rows.append(" ".join(map(str, fields)))
        expected.append(f"{int(bool(queries))} {drawn[0] if drawn else '-'}")
    output = subprocess.check_output(
        [sys.argv[2], "--credit-display"], input="\n".join(rows) + "\n", text=True
    )
    actual = output.splitlines()
    assert len(actual) == len(expected)
    for row, a, b in zip(rows, actual, expected):
        assert a == b, (row, a, b)
    print(
        f"PASS {len(rows)} offline credit strings, POS reads, placement, font style and layer"
    )


if __name__ == "__main__":
    main()

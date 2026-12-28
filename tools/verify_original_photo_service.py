"""Compare the original uploader setup and shutdown with mounted native services.

Only the supplied local PE and configuration are read. All original external
calls are intercepted. No client, camera or transport is opened by the PE.
"""

from pathlib import Path
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET

from verify_original_attract import Image, BASE, END
from verify_original_guest import DIGEST


def wire(node):
    yield f"B {node.tag} {len(node.attrib)}"
    for name, value in node.attrib.items():
        yield name + " " + value.encode("cp932").hex()
    if node.text and node.text.strip():
        yield "T " + node.text.encode("cp932").hex()
    for child in node:
        yield from wire(child)
    yield "E " + node.tag


def main():
    root = Path(sys.argv[1])
    raw = (root / "prop/uploader.xml").read_bytes()
    config = ET.fromstring(raw.decode("cp932"))
    game = Image(root / "modules/reflecbeat.dll", DIGEST)
    put, word = game.put, game.word

    def key(address):
        return bytes(game.u.mem_read(address, 64)).split(b"\0")[0].decode("ascii")

    def bind(address, fn):
        nonlocal next_stub
        next_stub += 16
        put(address, next_stub)
        game.stub(next_stub, fn)

    next_stub = END + 64
    requests = []
    released = []
    events = []

    def client(sp):
        assert (
            word(sp + 4) == 0x200000
            and key(word(sp + 8)) == "SHIFT_JIS"
            and not word(sp + 12)
        )
        events.append("client")
        return 1

    def load(sp):
        assert key(word(sp + 4)) == "/prop/uploader.xml" and word(sp + 16) == 0x100000
        return BASE + 4096

    def mapped(sp):
        assert key(word(sp + 12)) == "config"
        return BASE + 6144

    def import_fields(sp):
        image = bytearray(24)
        for i in range(10):
            kind, optional, offset, size, ptr, default = struct.unpack(
                "<BBHIII", game.u.mem_read(word(sp + 16) + 16 * i, 16)
            )
            assert optional and size == {3: 1, 5: 2, 7: 4}[kind]
            node = config.find(key(ptr))
            if node is not None:
                assert node.attrib["__type"] == "u" + str(size * 8)
            value = int(node.text) if node is not None else default
            image[offset : offset + size] = value.to_bytes(size, "little")
        assert word(word(sp + 16) + 160) == 255
        game.u.mem_write(word(sp + 12), bytes(image))
        return 1

    def alloc(sp):
        requests.append(word(sp + 4))
        return BASE + 1024 * len(requests)

    def register(sp):
        assert key(word(sp + 4)) == key(word(sp + 8)) == "uploader" and not word(
            sp + 12
        )
        entries = word(sp + 16)
        assert [key(word(entries + i * 28)) for i in range(2)] == [
            "declareUpload",
            "commitUpload",
        ]
        assert not word(entries + 56)
        events.append("registered")
        return 0

    def worker(sp):
        assert [word(sp + i) for i in (4, 8, 12, 16)] == [
            0x100559D0,
            0x124758B0,
            4096,
            2,
        ]
        events.append("worker")
        return 9

    def record(name, value=0):
        def callback(sp):
            events.append(name)
            return value

        return callback

    def release(sp):
        released.append((word(sp + 4) - BASE) // 1024)
        return 0

    bind(0x1018950C, client)
    game.stub(0x1002F6DC, lambda sp: BASE + 8192)
    game.stub(0x1002F2A9, lambda sp: 0)
    bind(0x101896D4, load)
    bind(0x101896D0, mapped)
    bind(0x10189614, import_fields)
    bind(0x10189670, alloc)
    bind(0x10189754, record("property", 7))
    bind(0x10189744, record("root", 8))
    bind(0x10189514, register)
    bind(0x10189674, record("mutex", 5))
    bind(0x10189678, record("event", 6))
    bind(0x101896A8, worker)
    game.stub(0x10056E10, lambda sp: 0)
    bind(0x1018967C, record("signal"))
    bind(0x101896A4, record("join"))
    bind(0x101896A0, record("destroy"))
    bind(0x10189680, record("event-free"))
    bind(0x10189684, record("mutex-free"))
    bind(0x10189738, record("property-free"))
    bind(0x10189710, release)
    bind(0x10189510, record("client-free"))
    game.run(0x10053C60)
    expected = list(game.u.mem_read(0x124758B4, 24)) + requests + [0x200000, 0x98]
    assert word(0x12479070) == 1
    game.run(0x10056010)
    assert events == [
        "client",
        "property",
        "root",
        "registered",
        "mutex",
        "event",
        "worker",
        "mutex",
        "signal",
        "join",
        "destroy",
        "event-free",
        "mutex-free",
        "property-free",
        "client-free",
        "mutex-free",
    ], events
    assert released == [6, 5, 4, 3, 2, 1] and not word(0x12479070)
    source = " ".join([raw.hex(), "128", *wire(config), "X"])
    output = subprocess.check_output(
        [sys.argv[2], "--mounted", root], input=source, text=True
    )
    actual = list(map(int, output.split()))
    assert actual == expected, (actual, expected)
    print(
        "PASS mounted uploader.xml, 10 PE fields, 6 allocations, 2 method names, task and shutdown order"
    )
    print("Standard heap requests", requests)


if __name__ == "__main__":
    main()

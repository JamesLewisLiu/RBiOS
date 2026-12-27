"""Compare the original guest result dispatch clocks and outcome transition.

Use controlled graphics, audio and overlay calls. A 120-frame end marker
comes from the mounted clips. No executable code or game data is bundled.
"""

import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ESI as SI,
    UC_X86_REG_EAX as AX,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP,
)


def reference(image, route, skip):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    u.mem_map(0x20000000, 0x20000)
    scene, render, stack, end = 0x20001000, 0x20002000, 0x2001E000, 0x2001F000

    def put(addr, value):
        u.mem_write(addr, struct.pack("<I", value))

    def word(addr):
        return int.from_bytes(u.mem_read(addr, 4), "little")

    put(scene + 72, scene)
    put(scene + 80, 0x100C2E50)
    put(scene + 120, 256)
    put(scene + 316, scene + 1024)
    put(scene + 360, 0 if route == 8 else 2)
    put(scene + 368, int(route == 7))
    put(0x10A57DD8, render)
    put(0x10A57F58, scene + 2048)
    put(0x10A57F54, 0)
    put(0x12477DDC, 0)
    put(0x10A71F9C, scene + 4096)
    put(scene + 176, scene + 512)
    put(scene + 180, 25)
    put(scene + 512, scene + 768)
    service = {
        0x1006B150: 0,
        0x10051CF0: 0,
        0x10053820: 8,
        0x1006AF80: 0,
        0x10029800: 8,
        0x100297B0: 4,
        0x10167E10: 0,
        0x10167BB0: 0,
        0x10029810: 4,
        0x10096490: 0,
        0x10096190: 0,
        0x100616B0: 0,
        0x10029910: 0,
        0x100297E0: 12,
        0x100298F0: 0,
        0x1006BC80: 0,
        0x100539B0: 4,
    }

    def stub(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        result = 0
        if pc == 0x100616B0:
            result = int(skip and tick == 108)
        if pc == 0x10029910:
            result = 120
        if pc == 0x100298F0:
            result = int(tick == 222 or (skip and tick == 108))
        cpu.reg_write(AX, result)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 4 + service[pc])

    for pc in service:
        u.hook_add(UC_HOOK_CODE, stub, begin=pc, end=pc)
    result = []
    for tick in range(223):
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(SI, scene + 72)
        u.emu_start(0x1000DEC0, end, count=5000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4
        if not tick:
            continue
        result.append(
            [route, tick - 1]
            + [word(scene + k) for k in (80, 104, 112, 116, 124, 128)]
            + [u.mem_read(scene + 120, 1)[0]]
            + [word(render + k) for k in (744, 748, 752, 756)]
        )
        if word(scene + 104) == 0x100C2300:
            break
        if word(render + 748):
            put(render + 748, word(render + 748) - word(render + 744))
            put(render + 756, word(render + 756) + 1)
    return result


def continuation(image, route):
    """Execute the ordinary guest return path with a timed menu and a button edge."""
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    u.mem_map(0x20000000, 0x20000)
    scene, render, stack, end = 0x20001000, 0x20002000, 0x2001E000, 0x2001F000
    menu, board, net, table, services = (
        0x20003000,
        0x20004000,
        0x20005000,
        0x2000A000,
        0x2000B000,
    )

    def put(addr, value):
        u.mem_write(addr, struct.pack("<I", value))

    def word(addr):
        return int.from_bytes(u.mem_read(addr, 4), "little")

    put(scene, table)
    put(scene + 72, scene)
    put(scene + 80, 0x100C2D10)
    put(scene + 104, 0x100C2300)
    put(scene + 120, 257)
    put(scene + 176, scene + 512)
    put(scene + 180, 25)
    put(scene + 344, scene + 1024)
    put(scene + 368, int(route == 7))
    put(0x10A57DD8, render)
    put(0x10A57F58, menu)
    put(0x10A57F5C, board)
    put(0x10A71078, board + 0x100)
    put(0x10A71068, board + 0x200)
    put(0x12477E84, net)
    put(0x10189724, services + 128)
    put(board, table)
    put(menu + 120, 1800)
    for i in range(3):
        ptr = 0x2000C000 + 512 * i
        put(scene + 300 + 4 * i, ptr)
        put(ptr, table)
    for off, pop in [(20, 4), (44, 4), (52, 4), (68, 0), (72, 0), (80, 0)]:
        put(table + off, services + off)
    pops = {
        services + k: v
        for k, v in [(20, 4), (44, 4), (52, 4), (68, 0), (72, 0), (80, 0), (128, 0)]
    }
    pops.update(
        {
            0x100A6080: 0,
            0x1007C100: 0,
            0x10029810: 4,
            0x10074100: 4,
            0x100C10F0: 0,
            0x1006BC80: 0,
        }
    )
    returned = []

    def stub(cpu, pc, size, args):
        sp = cpu.reg_read(SP)
        value = 0
        if pc == 0x100A6080:
            value = scene + 1536
        if pc == services + 80:
            value = int(route == 8 and word(scene + 128) == 5)
        if pc == services + 44:
            returned.append(word(sp + 4))
        cpu.reg_write(AX, value)
        cpu.reg_write(IP, word(sp))
        cpu.reg_write(SP, sp + 4 + pops[pc])

    for pc in pops:
        u.hook_add(UC_HOOK_CODE, stub, begin=pc, end=pc)
    rows = []
    for tick in range(1900):
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(SI, scene + 72)
        u.emu_start(0x1000DEC0, end, count=3000)
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4
        rows.append(
            [route]
            + [word(scene + k) for k in (80, 104, 112, 116, 124, 128)]
            + [u.mem_read(scene + 120, 1)[0]]
        )
        if returned:
            break
        if u.mem_read(menu + 101, 1)[0] and word(menu + 120):
            put(menu + 120, word(menu + 120) - 1)
    assert returned == [0] and word(render + 748) == 40 and word(render + 752) == 40
    return rows


def main():
    from verify_original_guest import DIGEST

    root = Path(sys.argv[1])
    raw = (root / "modules/reflecbeat.dll").read_bytes()
    assert hashlib.sha256(raw).hexdigest() == DIGEST
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    for mode in ("versus", "result-rank"):
        expected = [
            r
            for route in (8, 7)
            for r in reference(image, route, mode == "result-rank")
        ]
        output = subprocess.check_output([sys.argv[2], "--" + mode, root], text=True)
        actual = [
            list(map(int, line.split()[1:]))
            for line in output.splitlines()
            if line.startswith("result ")
        ]
        assert len(expected) == len(actual), (mode, len(expected), len(actual))
        for a, b in zip(expected, actual):
            assert a == b, (mode, a, b)
        print(f"PASS {len(actual)} result display callbacks for {mode}")
        if mode == "versus":
            expected = [r for route in (8, 7) for r in continuation(image, route)]
            actual = [
                list(map(int, line.split()[1:]))
                for line in output.splitlines()
                if line.startswith("continuation ")
            ]
            assert len(expected) == len(actual), (len(expected), len(actual))
            for a, b in zip(expected, actual):
                assert a == b, (a, b)
            print(f"PASS {len(actual)} guest continuation callbacks through return")


if __name__ == "__main__":
    main()

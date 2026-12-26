"""Compare battle flow, song eligibility and the music selection load worker.

Run only against the pinned PE in isolated guest memory. Replace AVS, allocation,
image loads and clock services. The independent guest-session oracle covers
1008D5E0. No host files are written by the original code.
"""
import argparse
from datetime import datetime, timezone
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EDI as DI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def trace(image, variant):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0, 4096)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    cpu.mem_map(0x20000000, 0x800000)
    common, phase, stages, account = 0x20000000, 0x20001000, 0x20002000, 0x20007000
    player, config, cabinet, params = 0x20008000, 0x20009000, 0x2000A000, 0x2000B000
    scene, flow, menu, vector = 0x2000C000, 0x2000D000, 0x2000E000, 0x20010000
    music, records = 0x20100000, 0x20400000
    heap, stack, end = 0x20500000, 0x207F0000, 0x207FF000
    blocks, rows, requests = [], [], []
    clock = 1672531200 + 40 * 86400 * variant
    local = int(variant == 1)

    def put(p, value):
        cpu.mem_write(p, struct.pack("<I", value & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    for address, value in (
        (0x10A71050, common), (0x10A71054, phase), (0x10A71058, stages),
        (0x10A7105C, account), (0x10A71068, player), (0x10A7106C, config),
        (0x10A71070, music), (0x10A71074, records), (0x10A71078, cabinet),
        (0x10A71094, params), (0x10A57F58, menu), (0x12477E7C, 0x20020000),
        (flow, 0x1028CFB4 if local else 0x1028D01C), (menu + 88, 1),
        (common + 4, int(variant == 2)), (phase + 52, 1),
        (account + 8, 0x11223344), (account + 24, local), (account + 32, 5),
        (stages + 0x29BC, variant), (cabinet + 20, 2), (cabinet + 24, 1),
        (params + 164, 8), (0x101896F0, end + 0x100),
    ):
        put(address, value)
    cpu.mem_write(config + 8, bytes((17 * i + 3) & 255 for i in range(220)))
    put(config + 72, 44)
    put(config + 76, 2)
    for i in range(945):
        rule = music + 0x1EBE18 + 144 * i
        put(rule + 24, 5)
        for j in range(4):
            put(rule + 28 + 4 * j, -1 if (i + j) % 7 else 3)
            put(records + 0x90 + 148 * (i + 945 * j), (i + j) % 3)

    def hook(cpu, addr, size, _):
        nonlocal heap
        sp = cpu.reg_read(SP)
        pop = value = 0
        if addr == 0x1008D5E0:
            if word(sp + 4) != music:
                raise ValueError("Wrong music owner")
            pop = 4
        elif addr == 0x10068250:
            requests.append(tuple(word(sp + i) for i in (4, 8, 12)))
            pop = 12
        elif addr == 0x10033A90:
            value = word(sp + 4)
            cpu.mem_write(value, bytes([word(sp + 8) & 255]) * word(sp + 12))
        elif addr == 0x1002F35D:
            length = word(sp + 4)
            value = heap
            heap += (length + 15) & ~15
            if heap >= stack - 4096:
                raise ValueError("Selection heap exceeded")
            blocks.append((value, length))
        elif addr == 0x100685C0:
            pop, value = 4, word(sp+4)
        elif addr == 0x1006A860:
            value = 1
        elif addr == 0x10065110:
            value = clock
        elif addr == end + 0x100:
            if word(sp + 8) != clock:
                raise ValueError("Wrong AVS clock")
            month = datetime.fromtimestamp(clock, timezone.utc).month
            cpu.mem_write(word(sp + 4) + 12, bytes([month - 1]))
        elif addr == 0x10010630 and word(sp) == 0x100AA525:
            # Reserve the vector in advance. The original append and shuffle run.
            value, pop = word(sp + 4), 4
            put(value, vector)
            put(vector, value)
            put(value + 12, vector + 4)
            put(value + 16, vector + 4)
            put(value + 20, vector + 4096)
        elif addr == 0x10084D10:
            value = params
        elif addr == 0x100B2A40:
            rows.append(cpu.reg_read(DI))
            value = 1
        elif addr == 0x100B2880:
            value = 1
        elif addr != 0x1002F337:
            return
        cpu.reg_write(AX, value)
        cpu.reg_write(SP, sp + 4 + pop)
        cpu.reg_write(IP, word(sp))

    for address in (0x1008D5E0, 0x10068250, 0x10033A90, 0x1002F35D, 0x1006A860, 0x100685C0,
                    0x10065110, end + 0x100, 0x10010630, 0x10084D10, 0x100B2A40,
                    0x100B2880, 0x1002F337):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    def run(entry, owner, *args):
        cpu.reg_write(SP, stack)
        cpu.reg_write(CX, owner)
        cpu.reg_write(CW, 0x37F)
        put(stack, end)
        for i, value in enumerate(args):
            put(stack + 4 * (i + 1), value)
        try:
            cpu.emu_start(entry, end, count=6000000)
        except Exception as e:
            raise ValueError(f"Entry {entry:08x} failed at {cpu.reg_read(IP):08x}") from e
        if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack + 4 + len(args) * 4:
            raise ValueError(f"Entry {entry:08x} did not return cleanly")

    run(word(word(flow) + 52), flow, 0)
    setup = cpu.mem_read(0x1247C580, 280)
    run(0x1006ABF0, flow, 0, 0)
    if requests or word(flow + 44) != 1:
        raise ValueError("Early battle dispatch")
    run(0x1006ABF0, flow, 0, 0)
    if requests != [(25, 0, 0)] or word(flow + 44) != 2 or word(flow + 48) != 25:
        raise ValueError("Incorrect first child")
    run(0x100E3220, scene, scene)
    owner = cpu.mem_read(scene + 44, 0x220 - 44)
    if len(blocks) != 4:
        raise ValueError("Unexpected selection constructor allocations")
    for field, (ptr, _) in zip((0x9C, 0xB0, 0x1D4, 0x1EC), blocks):
        if word(scene + field) != ptr:
            raise ValueError("Unexpected selection container owner")
        struct.pack_into("<I", owner, field - 44, 0)
    blocks.clear()
    run(0x100E5680, scene, 0)
    flags = cpu.mem_read(0x10A6F8A8, 348)
    run(0x100E41E0, scene)
    results = [setup, flags, cpu.mem_read(0x1247C580, 280), cpu.mem_read(0x12476A48, 945)]
    results.extend(cpu.mem_read(0x12476E00 + i * 4, 4) for i in range(945))
    children = [f"{len(owner)} {hashlib.md5(owner).hexdigest()}"]
    for p, size in blocks:
        data = cpu.mem_read(p, size)
        for offset in range(0, size - 3, 4):
            pointer = struct.unpack_from("<I", data, offset)[0]
            if 0x20500000 <= pointer < heap:
                for index, (base, length) in enumerate(blocks, start=1):
                    if base <= pointer < base + length:
                        struct.pack_into("<I", data, offset, (index << 16) | (pointer - base))
                        break
                else:
                    raise ValueError("Unmatched child pointer")
        children.append(f"{size} {hashlib.md5(data).hexdigest()}")
    return [value.hex() for value in results], children, rows


def check(expected, actual, name):
    if len(expected) != len(actual):
        raise ValueError(f"{name} sizes: {len(expected)}, {len(actual)}")
    for i, (a, b) in enumerate(zip(expected, actual)):
        if a != b:
            at = next((k for k, (x, y) in enumerate(zip(a, b)) if x != y), 0)
            raise ValueError(f"{name} row {i} column {at}: {a[at:at+55]} vs {b[at:at+55]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("processes", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    native = subprocess.check_output(
        [str(args.data.resolve()), "--battle-data", str(args.module)], text=True
    ).splitlines()
    components = subprocess.check_output(
        [str(args.processes.resolve()), "--battle"], text=True
    ).splitlines()
    expected = []
    for i in range(3):
        data, blocks, rows = trace(image, i)
        expected.extend(data)
        check(blocks + [f"row {row}" for row in rows], components, "Selection worker")
    check(expected, native, "Battle data")
    print("PASS three battle entries, 945 songs and 3780 charts per entry,",
          len(blocks) - 1, "worker allocations,", len(rows), "package requests")


if __name__ == "__main__":
    main()

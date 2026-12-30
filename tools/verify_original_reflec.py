"""Check the native two-axis flick against the supplied build in isolation."""

import itertools
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, chart, config, end, manager, note, put, remote, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_FPCW


def original(dx, dy, phase):
    slot = config + 4 + 14 * 64
    put(slot, int(phase != 0))
    put(slot + 24, 384 + dx)
    put(slot + 28, 680 + dy)
    put(slot + 32, phase)
    if call(0x10178850, eax=7, ebx=remote, edi=remote + 4) & 255:
        inputs = struct.unpack("<II", u.mem_read(remote, 8))
        if call(0x100A2CC0, inputs, esi=remote + 8, edx=remote + 12) & 255:
            return struct.unpack("<ii", u.mem_read(remote + 8, 8))
    return -1, -1


def check_effects():
    """Observe original pool indices and rotation at the two display receivers."""
    actor, table = scratch + 0x7000, scratch + 0x8000
    components = (scratch + 0x9000, scratch + 0xA000)
    put(0x124792A0, scratch + 0x6000)
    put(actor, table)
    put(actor + 20, 1)
    put(actor + 120, table)
    put(note + 100, 195)
    put(note + 104, 661)
    for i, obj in enumerate(components):
        put(actor + 112 + 4*i, obj)
        put(obj, table)
        put(obj + 128, obj + 144)
        put(obj + 144, table)

    # Scratch receivers acknowledge update, enable, angle and position calls.
    for offset, size in ((12, 0), (24, 4), (32, 4), (36, 8)):
        put(table + offset, end + offset)
        u.mem_write(end + offset, b"\xc2" + struct.pack("<H", size))
    angles, positions = [], []

    def observe(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        if pc == end + 32:
            angles.append(struct.unpack("<I", cpu.mem_read(sp + 4, 4))[0])
        if pc == end + 36:
            positions.append(struct.unpack("<ii", cpu.mem_read(sp + 4, 8)))

    hook = u.hook_add(UC_HOOK_CODE, observe, begin=end + 32, end=end + 36)
    commands, expected = [], []
    try:
        for side, region in itertools.product(range(2), range(2)):
            put(chart + 328, side)
            put(chart + 284, region)
            for obj in components:
                put(obj + 116, 0)
            call(0x1015CB90, (actor,), eax=note)
            pools = [int.from_bytes(u.mem_read(obj + 112, 4), "little") for obj in components]
            for obj in components:
                put(obj + 116, obj + 128)
            for dx, dy in itertools.product(range(-8, 9), repeat=2):
                if not dx and not dy:
                    continue
                angles.clear()
                positions.clear()
                put(actor + 292, 0)
                u.mem_write(note + 176, struct.pack("<ff", dx, dy))
                call(0x1015CCD0, ecx=actor)
                assert positions == [(195, 661)] * 2
                assert len(angles) == 2 and angles[0] == angles[1]
                commands.append(f"{side} {region} {dx} {dy}")
                expected.append((*pools, angles[0]))
    finally:
        u.hook_del(hook)
    exe = ROOT / ".build" / ("rbgamepresentation.exe" if sys.platform == "win32" else "rbgamepresentation")
    rows = subprocess.check_output([exe, "--reflec-motion"], input="\n".join(commands) + "\n", text=True)
    actual = [tuple(map(int, line.split())) for line in rows.splitlines()]
    assert len(expected) == len(actual)
    for command, want, got in zip(commands, expected, actual):
        if want != got:
            raise AssertionError((command, want, got))
    print(f"PASS {len(expected)} Just Reflec pool pairs and actor rotations")


def main():
    u.reg_write(UC_X86_REG_FPCW, 0x027F)  # Same startup precision as verify_frame.py.
    put(0x1247901C, manager)
    put(manager + 212, config)
    put(config + 4, 1)
    put(config + 8, 3)
    slot = config + 4 + 14 * 64
    put(slot + 4, 7)
    put(slot + 8, 384)
    put(slot + 12, 680)
    cases = list(itertools.product(range(-70, 71), range(-70, 71), [2]))
    cases.extend(itertools.product([-60, 0, 60], [-50, 0, 50], [0, 1, 4]))
    exe = ROOT / ".build" / ("rbstagesession.exe" if sys.platform == "win32" else "rbstagesession")
    wire = "".join(f"{384+x} {680+y} {phase}\n" for x, y, phase in cases)
    rows = subprocess.check_output([exe, "--reflec"], input=wire, text=True).splitlines()
    assert len(rows) == len(cases)
    for case, row in zip(cases, rows):
        expected = original(*case)
        actual = tuple(map(int, row.split()))
        if expected != actual:
            raise AssertionError((case, expected, actual))
    print(f"PASS {len(rows)} original flick decisions, directions and route kinds")
    check_effects()


if __name__ == "__main__":
    main()

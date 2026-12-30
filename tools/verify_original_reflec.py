"""Check the native two-axis flick against the supplied build in isolation."""

import itertools
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, config, manager, put, remote, u

from unicorn.x86_const import UC_X86_REG_FPCW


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


if __name__ == "__main__":
    main()

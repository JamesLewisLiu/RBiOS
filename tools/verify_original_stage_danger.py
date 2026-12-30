"""Compare the stage life warning with the isolated original x86 dispatcher.

Only visibility and color calls on the two scratch displays are intercepted.
The original callbacks select and round the gauges and compute both fades.
"""

import struct
import subprocess
import sys

from original_score_fixture import ROOT, battle, end, put, scratch, stack, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_ECX as CX, UC_X86_REG_EDI as DI, UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)


IDLE, FADE_IN, FADE_OUT = 0x1014C2A0, 0x1014C120, 0x1014CCE0


def scenarios():
    empty = (0.0, 0.0, 0.0, 0.0, 100.0, 200.0, 300.0, 400.0)
    for mode in (0, 5, 255):
        yield mode, "disabled or invalid", [empty] * 24

    for mode in range(1, 5):
        def frame(gauge, maximum):
            # Leave both safe and low values in the unselected slots.
            values = [1.0, 50.0, 3.0, 70.0, 40.0, 50.0, 60.0, 70.0]
            values[mode - 1] = gauge
            values[mode + 3] = maximum
            return tuple(values)

        # 30.125 rounds up to 31, above 30% of 101. The exact 30/100
        # boundary must both start the warning and keep it fully visible.
        above = frame(30.125, 101.0)
        boundary = frame(30.0, 100.0)
        yield mode, "threshold", [above] * 3 + [boundary] * 26 + [above] * 25

        # Straddle 1499.7 after ceil and reset with fade-out still pending.
        high = frame(1499.125, 4999.0)
        low = frame(1498.875, 4999.0)
        yield mode, "fractional boundary", [high] + [low] * 21 + [high]

        # Only the maximum changes. Rounding 99.25 up to 100 triggers
        # the warning, then recovery during fade-in must wait for age 20.
        safe = frame(30.0, 99.0)
        rounded = frame(30.0, 99.25)
        yield mode, "early recovery", [safe, rounded] + [safe] * 46

        # Drain again on the first fade-out frame and stay low through
        # the return to idle. Both layers must hide before re-entry.
        drained = frame(0.0, 5000.0)
        full = frame(5000.0, 5000.0)
        yield mode, "re-entry", [drained] * 21 + [full] + [drained] * 46 + [full] * 25


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def original(cases):
    actor = scratch + 0x5000
    array, table = scratch + 0x9000, scratch + 0x9100
    left, right = scratch + 0x9200, scratch + 0x9300
    writes = {left: [], right: []}
    for index, receiver in enumerate((left, right), 1):
        put(array + 4 * index, receiver)
        put(receiver, table)

    def display(cpu, pc, size, slot):
        sp = cpu.reg_read(SP)
        writes[cpu.reg_read(CX)].append((slot, read(sp + 4)))
        if slot == 64:
            assert read(sp + 8) == read(sp + 12) == read(sp + 16) == 0x3F800000
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + (8 if slot == 16 else 20))

    hooks = []
    for slot in (16, 64):
        pc = end + 0x700 + slot
        put(table + slot, pc)
        hooks.append(u.hook_add(UC_HOOK_CODE, display, slot, begin=pc, end=pc))

    u.reg_write(CW, 0x37F)
    try:
        for mode, name, frames in cases:
            u.mem_write(actor, bytes(0x33B4))
            put(actor + 0x64, actor)
            put(actor + 0x68, IDLE)
            u.mem_write(actor + 0x81, b"\x01")
            put(actor + 0x94, array)
            put(actor + 0x98, 3)
            put(actor + 0x33B0, mode)
            visible = None
            for tick, values in enumerate(frames):
                u.mem_write(battle + 20, struct.pack("<4f", *values[:4]))
                u.mem_write(battle + 60, struct.pack("<4f", *values[4:]))
                writes[left].clear()
                writes[right].clear()

                # Enter 1014BFF0 after unrelated child updates. Run the
                # pending commit, callback and age increments up to the pops.
                u.reg_write(DI, actor)
                u.reg_write(SP, stack + 60000)
                u.emu_start(0x1014C077, 0x1014C0E2, count=10000)
                assert u.reg_read(IP) == 0x1014C0E2 and u.reg_read(SP) == stack + 60000
                current = read(actor + 0x68)
                age = read(actor + 0x84) - 1
                pending = read(actor + 0x74)
                assert current in (IDLE, FADE_IN, FADE_OUT) and age >= 0
                assert writes[left] == writes[right], (mode, name, tick, writes)
                updates = dict(writes[left])
                visible = updates.get(16, visible)
                assert visible in (0, 1)
                opacity = updates[64] if visible else 0
                yield (mode, name, tick, values), (current, age, pending, visible, opacity)
    finally:
        for hook in hooks:
            u.hook_del(hook)


def verify():
    cases = list(scenarios())
    expected = list(original(cases))
    commands = []
    for mode, _, frames in cases:
        commands.append(f"{len(frames)} {mode}")
        commands.extend(" ".join(map(str, frame)) for frame in frames)
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rboriginalprocesses" + suffix)
    output = subprocess.check_output([exe, "--stage-danger"], input="\n".join(commands) + "\n",
                                     text=True)
    lines = output.splitlines()
    if len(lines) != len(expected):
        raise AssertionError(f"Expected {len(expected)} life warning frames, got {len(lines)}")
    for (case, want), line in zip(expected, lines):
        actual = tuple(map(int, line.split()))
        if actual != want:
            raise AssertionError((case, want, actual))
    print(f"PASS {len(expected)} original life warning frames in {len(cases)} scenarios")


if __name__ == "__main__":
    verify()

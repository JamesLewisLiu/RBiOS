"""Compare stage clock updates and audio drift samples with the isolated original x86.

Set RBIOS_GAME_ROOT to the supplied build. Use --oracle-only without a host build.
Both adapters read and write independent rows of decimal integers until EOF.

--stage-drift
Input   tick timing streamMs counter
Output  drift updatedCounter

streamMs is an unsigned 32-bit cursor. Tick, timing, drift and counter are signed.

--stage-clock
Input   phase pending tick timing streamMs drift lastDrift delay positive negative hold
Output  slow fast lastDrift delay positive negative hold tick

The entry state follows phase dispatch. Pending is -1 when idle. Timing is
sheet +84 in ticks. Drift is the signed millisecond sample at 12479310.
The final five input fields are game +128/+156/+168/+172/+216. Slow and
fast are the two predicate results (0 or 1). Only phase 2 runs the play
callback. Other phases exercise the guards without their own callbacks.
"""

import argparse
from itertools import product
import subprocess
import sys

from original_score_fixture import ROOT, call, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EAX as AX, UC_X86_REG_EIP as IP, UC_X86_REG_ESP as SP
from unicorn.x86_const import UC_X86_REG_FPCW as CW


CLOCK = 0x12479308
STATE = (128, 156, 168, 172, 216)


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little", signed=True)


def drift_cases():
    low, high = -(1 << 31), (1 << 31) - 1
    # Nonpositive ticks take priority even when synthetic frames remain.
    yield from product((low, -150, -1, 0), (-2, 0, 7), (0, 98583), (-1, 0, 1, 3))
    # Positive counters suppress the stream read. Include both shift boundaries.
    yield from product((1, 5915), (-1, 2), (0, 98583),
                       (1, 2, 3, 25, 0x07FFFFFF, 0x08000000, 0x10000000, high))
    # The two x87 conversions truncate independently, including negative offsets.
    # 98583 and 114666 are stream positions from the mounted guest route.
    yield from product((1, 2, 3, 59, 60, 61, 5856, 5915, 6880, 128849019, high),
                       (low, -7, -2, -1, 0, 1, 2, 7, high),
                       (0, 1, 16, 17, 98583, 114666, high, 0x80000000, 0xFFFFFFFF),
                       (low, -1, 0))
    for delta in (-51, -50, -49, -11, -10, -9, 0, 9, 10, 11, 49, 50, 51):
        yield 60, 0, 1000 + delta, 0


def drift_oracle():
    def stream_position(cpu, pc, size, context):
        nonlocal queries
        sp = cpu.reg_read(SP)
        assert read(sp) == 0x10148C89 and read(sp + 4) == 0
        queries += 1
        cpu.reg_write(AX, stream_ms)
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + 8)

    rows = []
    original_cw = u.reg_read(CW)
    hook = u.hook_add(UC_HOOK_CODE, stream_position, begin=0x10051960, end=0x10051960)
    try:
        u.reg_write(CW, 0x027F)  # Original 53-bit x87 precision before the temporary truncation mode.
        for inputs in drift_cases():
            tick, timing, stream_ms, counter = inputs
            queries = 0
            put(CLOCK, tick)
            put(CLOCK + 8, 0x55555555)
            put(CLOCK + 48, timing)
            put(CLOCK + 64, counter)
            call(0x10148C10, esi=CLOCK)
            result = read(CLOCK + 8), read(CLOCK + 64)
            assert queries == int(tick > 0 and counter <= 0), inputs
            assert u.reg_read(CW) == 0x027F, inputs

            # Independently check the x86 output with exact integer arithmetic.
            updated = counter
            if tick <= 0:
                drift = 0
            elif counter > 0:
                drift = 16 * counter + 10
                updated -= 1
            else:
                offset = abs(timing) * 1000 // 60
                drift = stream_ms + (-offset if timing < 0 else offset) - tick * 1000 // 60
            signed = (drift + 0x80000000) % 0x100000000 - 0x80000000
            assert result == (signed, updated), (inputs, result, signed, updated)
            rows.append((inputs, result))
    finally:
        u.hook_del(hook)
        u.reg_write(CW, original_cw)
    return rows


def cases():
    # Each comparison is strict. Include the update after a counter reaches 21.
    drift = (-75, -51, -50, -49, -11, -10, -9, 0, 9, 10, 11, 49, 50, 51, 75)
    counts = (0, 1, 19, 20, 21)
    for ms, delta, pos, neg, hold in product((0, 1, 98583), drift, counts, counts, (0, 1, 2)):
        yield 2, -1, 5855, 0, ms, delta, 37, 0, pos, neg, hold

    # Before the music starts, delay can request an extra callback even if
    # the first predicate just requested a hold. The fast path can skip +128.
    for timing, distance, delay, ms, delta, hold in product(
            (-4, 0, 7), (-1, 0, 1), (1, 25), (0, 1), (-51, -11, 0, 51), (0, 1, 2)):
        yield 2, -1, timing + distance, timing, ms, delta, -23, delay, 20, 20, hold

    for phase, pending, delta, hold in product(range(5), range(-1, 5), (-51, 51), (0, 1)):
        yield phase, pending, -150, 0, 1, delta, 17, 1, 21, 21, hold


def oracle():
    game, methods, callback, sheet, bank, pool, actor = (scratch + i * 0x100 for i in range(32, 39))
    # Keep the original +120/+116 methods. Replace unrelated virtual calls
    # with the empty 1015E670 method, including phase entry and result polling.
    put(game, methods)
    for slot in (8, 12, 48, 52, 56, 60, 96, 108, 112):
        put(methods + slot, 0x1015E670)
    for slot, address in ((120, 0x1015EFD0), (116, 0x1015F040)):
        assert read(0x1028D9C4 + slot) == address
        put(methods + slot, address)
    for offset, owner in ((4, callback), (60, sheet), (76, bank), (80, actor),
                          (88, actor), (200, pool)):
        put(game + offset, owner)
    put(game + 224, 12000)  # Keep the separate duration callback out of these cases.
    put(pool + 4, actor)
    put(pool + 36, actor)
    put(actor, methods)
    put(callback, game)
    put(callback + 28, 0x100)  # +29 enables 10008D60.

    decisions = []

    def intercept(cpu, pc, size, context):
        if pc in (0x10160523, 0x1016053B):
            # Capture AL immediately after each predicate, before either test.
            decisions.append((pc, cpu.reg_read(AX) & 255))
            return
        sp = cpu.reg_read(SP)
        if pc == 0x10051960:
            assert read(sp + 4) == 0
            cpu.reg_write(AX, stream_ms)
        # Skip the audio query, sound drain and note cleanup only.
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + (8 if pc == 0x10051960 else 4))

    hooks = [u.hook_add(UC_HOOK_CODE, intercept, begin=pc, end=pc)
             for pc in (0x10160523, 0x1016053B, 0x10051960, 0x10163CE0, 0x101577D0)]
    rows = []
    try:
        for inputs in cases():
            phase, pending, tick, timing, stream_ms, drift, *state = inputs
            decisions.clear()
            put(game + 12, phase)
            put(game + 16, pending)
            put(game + 132, 0)
            put(sheet + 84, timing)
            for offset, value in zip(STATE, state):
                put(game + offset, value)
            put(callback + 4, 0x1015FC60 if phase == 2 else 0)
            put(callback + 32, 0)
            put(callback + 36, 0)
            u.mem_write(bank, bytes(104))
            u.mem_write(CLOCK, bytes(76))
            put(CLOCK, tick)
            put(CLOCK + 8, drift)
            put(CLOCK + 20, 0x42F00000)  # 120 BPM, no changes or scheduled cues.
            put(0x12476A10, 0)
            call(0x10160510, ecx=game)
            assert [pc for pc, _ in decisions] == [0x10160523, 0x1016053B], inputs
            slow, fast = (value for _, value in decisions)
            callbacks = 1 + fast if phase == 2 else 0
            assert read(game + 132) == fast, inputs
            assert read(callback + 32) == callbacks, inputs
            result = (slow, fast, *(read(game + offset) for offset in STATE), read(CLOCK))
            # Check the isolated callback wiring independently of the adapter.
            # A new slow decision replaces even a pre-existing two-tick hold.
            hold = 1 if slow else state[-1]
            consumed = min(hold, callbacks)
            assert result[-2:] == (hold - consumed, tick + callbacks - consumed), (inputs, result)
            if phase != 2 or pending != -1:
                assert result[:6] == (0, 0, *state[:4]), (inputs, result)
            rows.append((inputs, result))
    finally:
        for hook in hooks:
            u.hook_del(hook)
    return rows


def compare(rows, option="--stage-clock"):
    exe = ROOT / ".build" / ("rboriginalprocesses.exe" if sys.platform == "win32" else "rboriginalprocesses")
    commands = "".join(" ".join(map(str, inputs)) + "\n" for inputs, _ in rows)
    lines = subprocess.check_output([exe, option], input=commands, text=True, timeout=30).splitlines()
    if len(lines) != len(rows):
        raise AssertionError(f"{option} returned {len(lines)} rows, expected {len(rows)}")
    for index, ((inputs, expected), line) in enumerate(zip(rows, lines), 1):
        if tuple(map(int, line.split())) != expected:
            raise AssertionError(f"{option} row {index} input {inputs}, x86 {expected}, native {line!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--oracle-only", action="store_true", help="run the x86 fixture without the native adapter")
    args = parser.parse_args()
    rows = oracle()
    if not args.oracle_only:
        compare(rows)
    mode = "x86 only" if args.oracle_only else "x86 and native"
    print(f"PASS {len(rows)} stage clock updates ({mode})")
    samples = drift_oracle()
    if not args.oracle_only:
        compare(samples, "--stage-drift")
    print(f"PASS {len(samples)} stage drift samples ({mode})")

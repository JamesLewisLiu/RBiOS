"""Check the isolated MBR service publication poll against optional native batch output."""

import argparse
from collections import Counter
import hashlib
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys


SHA256 = "ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8"
POLL = 0x100A1FA0
PUBLICATION_PTR = 0x12477E60
IAT = {11: 0x10189534, 12: 0x10189538}
OFFSETS = (4, 12, 16, 20, 668)
FIELDS = ("state", "reason", "code", "detail", "latched", "bootCalls", "liveCalls")


def cases():
    # Distinct details identify which pair survived, including when both codes match.
    prior = ((0, 0), (2003, 0xFFFFFFFF))
    boot = ((0, 0), (2003, 0xB001), (2012, 0xB002), (0xFFFFFFFF, 0x80000000))
    live = ((0, 0), (2003, 0xC001), (2012, 0xC002), (0x10007DC, 0xFFFFFFFF))
    for flags in itertools.product((0, 1), repeat=3):
        for previous, latch in itertools.product(prior, (0, 1)):
            prefix = (*flags, *previous, latch)
            if flags != (1, 0, 1):
                yield (*prefix, 1, *boot[2], 3, *live[2])
                continue
            for bp, boot_pair, lp, live_pair in itertools.product(
                (0, 1, 2, 3, 4, 0x80000000), boot, (0, 1, 2, 3, 4, 5, 0xFFFFFFFF), live
            ):
                yield (*prefix, bp, *boot_pair, lp, *live_pair)


def expected_trace(row):
    """Check even stores of unchanged values and boot writes superseded by live results."""
    enabled, blocked, started, _, _, latch, bp, bc, bd, lp, lc, ld = row
    calls, writes = [], []
    reason = 0
    if not enabled:
        state = 5
    elif blocked:
        state = 3
    elif not started:
        state = 1
    else:
        calls.append(11)
        if bp:
            writes.extend(((16, bc), (20, bd)))
        if bp and bc == 2012:
            state, reason = 6, 7
        else:
            calls.append(12)
            if lc == 2012:
                state, reason = 6, 7
            else:
                state = {0: 1, 1: 2, 2: 3, 4: 4}.get(lp, 0)
                if lp == 2:
                    writes.extend(((16, lc), (20, ld)))
                elif lp == 3 and not latch:
                    writes.append((668, 1))
    writes.extend(((12, reason), (4, state)))
    return calls, writes


def reference(root):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
    from unicorn.x86_const import UC_X86_REG_EAX as EAX, UC_X86_REG_EIP as EIP, UC_X86_REG_ESP as ESP

    data = (root / "modules/reflecbeat.dll").read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError("Unexpected reflecbeat.dll SHA-256")
    pe = pefile.PE(data=data, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
    slots = {
        imp.ordinal: imp.address
        for module in pe.DIRECTORY_ENTRY_IMPORT if module.dll.lower() == b"libavs-win32-ea3.dll"
        for imp in module.imports if imp.ordinal in IAT
    }
    if slots != IAT:
        raise ValueError(f"Unexpected EA3 imports {slots}")

    # Copy only this function and its five-entry jump table at 0x100A2140.
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    publication, started_ptr, stack, end = 0x60000000, 0x60001000, 0x60002800, 0x60003000
    for address in (POLL, 0x100A2140, PUBLICATION_PTR, IAT[11], publication, started_ptr, stack, end):
        u.mem_map(address & ~0xFFF, 4096)
    u.mem_write(POLL, pe.get_data(POLL - pe.OPTIONAL_HEADER.ImageBase, 0x100A2154 - POLL))
    u.mem_write(PUBLICATION_PTR, struct.pack("<I", publication))
    u.mem_write(stack, struct.pack("<II", end, started_ptr))
    calls, writes = [], []

    def reply(uc, address, size, ordinal):
        # Both cdecl calls receive separate, freshly zeroed code/detail locals.
        sp = uc.reg_read(ESP)
        code_ptr, detail_ptr = struct.unpack("<II", uc.mem_read(sp + 4, 8))
        local = stack - (16 if ordinal == 11 else 8)
        if (code_ptr, detail_ptr) != (local, local + 4) or any(uc.mem_read(local, 8)):
            raise AssertionError(f"Unexpected EA3 #{ordinal} output locals")
        calls.append(ordinal)
        phase, code, detail = row[6:9] if ordinal == 11 else row[9:12]
        uc.mem_write(local, struct.pack("<II", code, detail))
        uc.reg_write(EAX, phase)

    def store(uc, access, address, size, value, unused):
        if size != 4:
            raise AssertionError(f"Unexpected publication store width {size}")
        writes.append((address - publication, value))

    for ordinal, slot in slots.items():
        stub = end + ordinal * 16
        u.mem_write(slot, struct.pack("<I", stub))
        u.mem_write(stub, b"\xc3")  # ret, caller cleans up both arguments
        u.hook_add(UC_HOOK_CODE, reply, ordinal, begin=stub, end=stub)
    u.hook_add(UC_HOOK_MEM_WRITE, store, begin=publication, end=publication + 4095)

    for row in cases():
        enabled, blocked, started, code, detail, latch = row[:6]
        calls.clear()
        writes.clear()
        record = bytearray(2768)
        record[1], record[3] = enabled, blocked
        struct.pack_into("<II", record, 16, code, detail)
        struct.pack_into("<I", record, 668, latch)
        u.mem_write(publication, bytes(record))
        u.mem_write(started_ptr, struct.pack("<I", started))
        u.mem_write(stack - 16, b"\xA5" * 16)
        u.reg_write(ESP, stack)
        u.emu_start(POLL, end, count=128)
        if u.reg_read(EIP) != end or u.reg_read(ESP) != stack + 8 or u.reg_read(EAX) != publication:
            raise AssertionError(f"Unexpected poll return for {row}")
        expected = expected_trace(row)
        if (calls, writes) != expected:
            raise AssertionError(f"{row} expected {expected}, observed {(calls, writes)}")
        # The native comparison uses the actual post-call memory and hook counts.
        after = u.mem_read(publication, len(record))
        values = [struct.unpack_from("<I", after, offset)[0] for offset in OFFSETS]
        yield row, (*values, calls.count(11), calls.count(12))


def compare(executable, commands, results):
    output = subprocess.check_output(
        [executable, "--poll-batch"], input="\n".join(commands) + "\n", text=True, timeout=30
    ).splitlines()
    if len(output) != len(results):
        raise AssertionError(f"Expected {len(results)} poll results, received {len(output)}")
    for index, (command, original, line) in enumerate(zip(commands, results, output), 1):
        fields = line.split()
        if len(fields) != len(FIELDS):
            raise AssertionError(f"Poll {index} ({command}) received {len(fields)} fields")
        for name, ref, native in zip(FIELDS, original, fields):
            if str(ref) != native:
                raise AssertionError(f"Poll {index} ({command}) {name} original {ref}, native {native!r}")


def main():
    sys.dont_write_bytecode = True
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    parser.add_argument("--dependencies", type=Path, required=True)
    parser.add_argument("--executable", type=Path, help="Omit to check the x86 reference alone")
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    report = args.report
    if report.suffix.lower() != ".json" or report.resolve().is_relative_to(root) or report.exists():
        parser.error("Use a fresh .json report outside the original game directory")
    executable = args.executable.resolve(strict=True) if args.executable else None
    names = ("rboriginalgamenetwork", "rboriginalgamenetwork.exe")
    if executable and (executable.is_relative_to(root) or executable.name.lower() not in names):
        parser.error("Use the native rboriginalgamenetwork test executable outside the game directory")
    sys.path.insert(0, str(args.dependencies.resolve(strict=True)))
    commands, results = [], []
    coverage = Counter()
    for row, result in reference(root):
        commands.append(" ".join(map(str, row)))
        results.append(result)
        if not result[5]:
            coverage["disabled" if not row[0] else "blocked" if row[1] else "not_started"] += 1
        elif not result[6]:
            coverage["boot_2012"] += 1
        elif row[10] == 2012:
            coverage["live_2012"] += 1
        else:
            coverage[f"live_phase_{row[9]}"] += 1
    if executable:
        compare(executable, commands, results)
    summary = dict(
        status="passed" if executable else "reference-only",
        game_sha256=SHA256, function=f"0x{POLL:08X}", publication_offsets=OFFSETS,
        cases=len(results), boot_calls=sum(r[5] for r in results), live_calls=sum(r[6] for r in results),
        paths=coverage,
        published_2003=sum(r[2] == 2003 for r in results),
        states=dict(sorted(Counter(r[0] for r in results).items())),
        limits="One isolated poll per case. EA3 ordinals 11 and 12 use synthetic replies. "
               "No service requests, game process or surrounding update loop.",
    )
    with report.open("x", encoding="utf8") as file:
        json.dump(summary, file, indent=2)
        file.write("\n")
    print("Service poll", summary["status"], len(results), "cases")


if __name__ == "__main__":
    main()

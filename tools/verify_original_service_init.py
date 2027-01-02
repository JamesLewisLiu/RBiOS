"""Check the isolated MBR service initializer against optional native batch output."""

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
INIT, BOOT, OWNERS = 0x100A2270, 0x100A1B10, 0x1009F360
PUBLICATION_PTR = 0x12477E60
AVS = b"libavs-win32.dll"
IAT = {
    0x101896EC: (AVS, 98),
    0x101896F8: (AVS, 228),
    0x10189708: (AVS, 47),
    0x101896C0: (AVS, 197),
    0x10189534: (b"libavs-win32-ea3.dll", 11),
    0x10189214: (b"kernel32.dll", b"Sleep"),
}
FIELDS = ("result", "started", "byte0", "byte1", "byte2", "byte3",
          "storedCode", "storedDetail", "address", "pollCalls", "waits")


def cases():
    # Unavailability must discard even a usable input. Exercise both boundaries
    # of 169.254/16 and an address with only the final octet set.
    interfaces = (
        (0, (192, 0, 2, 37)), (1, (0, 0, 0, 0)), (1, (169, 254, 0, 0)),
        (1, (169, 254, 2, 37)), (1, (169, 254, 255, 255)),
        (1, (169, 253, 255, 255)), (1, (169, 255, 0, 0)),
        (1, (192, 0, 2, 37)), (1, (0, 0, 0, 1)), (1, (192, 0, 254, 169)),
    )
    # A boot code of 2000 with a nonzero detail distinguishes it from the IP error.
    boot = ((0, 0), (0, 0xFFFFFFFF), (2000, 7), (2003, 0x12345678), (2012, 0), (0xFFFFFFFF, 0x80000000))
    for enabled, (available, octets), pending, phase, pair, bound in itertools.product(
        (0, 1), interfaces, (0, 1, 4), (1, 2, 3, 0xFFFFFFFF), boot, (0, 1)
    ):
        yield enabled, int.from_bytes(bytes(octets), "little"), available, pending, phase, *pair, bound


def expected_writes(enabled, address, code, detail):
    """Include the transient 2000 store even when the boot helper clears it."""
    writes = [(0, 1, 1), (1, 1, enabled), (2, 1, 0)]
    blocked = enabled and (not address or address & 0xFFFF == 0xFEA9)
    if blocked:
        writes.extend(((16, 4, 2000), (3, 1, 1)))
    if not enabled or not code:
        writes.extend(((16, 4, 0), (20, 4, 0)))
    elif not blocked:
        writes.extend(((16, 4, code), (20, 4, detail)))
    return writes


def reference(root):
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
    from unicorn.x86_const import (
        UC_X86_REG_EAX as EAX, UC_X86_REG_ECX as ECX, UC_X86_REG_EDX as EDX,
        UC_X86_REG_EIP as EIP, UC_X86_REG_ESP as ESP,
    )

    data = (root / "modules/reflecbeat.dll").read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError("Unexpected reflecbeat.dll SHA-256")
    pe = pefile.PE(data=data, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
    slots = {
        imp.address: (module.dll.lower(), imp.name or imp.ordinal)
        for module in pe.DIRECTORY_ENTRY_IMPORT for imp in module.imports if imp.address in IAT
    }
    if slots != IAT:
        raise ValueError(f"Unexpected initializer imports {slots}")

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    publication, control, stack, stubs = 0x60000000, 0x60001000, 0x60002800, 0x60003000
    started, table = control + 32, stack - 0x78
    memset, divide = 0x10033A90, 0x1003F7E0
    addresses = (INIT, BOOT, OWNERS, memset, divide, PUBLICATION_PTR, 0x102AD000,
                 *IAT, publication, control, stack, stubs)
    for page in {address & ~0xFFF for address in addresses}:
        u.mem_map(page, 4096)

    # Omit the entire string block and the alternate owner creation path.
    # Stop as soon as the result is in EAX, before the compiler epilogue.
    strings, owner_check, boot_return, result = 0x100A238C, 0x100A2423, 0x100A2444, 0x100A245B
    for first, last in ((INIT, strings), (owner_check, 0x100A2428),
                        (0x100A243F, result), (BOOT, 0x100A1BAC)):
        u.mem_write(first, pe.get_data(first - pe.OPTIONAL_HEADER.ImageBase, last - first))
    u.mem_write(PUBLICATION_PTR, struct.pack("<I", publication))
    u.mem_write(stack, struct.pack("<II", 0, started))
    calls, writes = [], []

    def check(label, actual, expected):
        if actual != expected:
            raise AssertionError(f"{row} {label}: expected {expected}, observed {actual}")

    def fixture(uc, pc, size, op):
        sp = uc.reg_read(ESP)

        def args(n):
            return struct.unpack("<" + "I" * n, uc.mem_read(sp + 4, 4 * n))

        calls.append(op)
        value = 0
        if op == "clear":
            check("table clear", args(3), (table + 1, 0, 111))
            uc.mem_write(table + 1, bytes(111))
            value = table + 1
        elif op == 98:
            selector, dest, capacity = args(3)
            if selector == 7:
                check("interface query", (dest, capacity), (table, 112))
                check("empty table", uc.mem_read(table, 112), bytes(112))
                if available:
                    uc.mem_write(table, interface)
                    value = len(interface)
            else:
                check("secondary query", args(3), (8, publication + 568, 4))
        elif op == 228:
            check("interface copy", args(3), (publication + 540, table, 28))
            value = publication + 540
            uc.mem_write(value, bytes(uc.mem_read(table, 28)))
        elif op == 47:
            uc.reg_write(EDX, 0)  # Fixed zero clock in EDX:EAX.
        elif op == "divide":
            check("clock division", args(4), (0, 0, 1000, 0))
        elif op == 197:
            check("seed", args(1), (0,))
        elif op == 11:
            local = stack - 0x90 - 12
            check("boot outputs", args(2), (local, local + 4))
            check("boot locals", uc.mem_read(local, 8), bytes(8))
            if calls.count(11) > pending:
                uc.mem_write(local, struct.pack("<II", code, detail))
                value = phase
        elif op == b"Sleep":
            check("wait", args(1), (1,))
        elif op == "owners":
            value = bound
        else:
            raise AssertionError(op)
        uc.reg_write(EAX, value)

    def store(uc, access, address, size, value, unused):
        writes.append((address - publication, size, value))

    def observe_boot(uc, pc, size, unused):
        # Workspace failure returns 2 even when a boot error already implies failure.
        calls.append(("boot", uc.reg_read(EAX)))

    def stub(target, op, pop=0):
        u.mem_write(target, b"\xc2" + struct.pack("<H", pop) if pop else b"\xc3")
        u.hook_add(UC_HOOK_CODE, fixture, op, begin=target, end=target)

    for i, (slot, (_, op)) in enumerate(IAT.items()):
        target = stubs + 16 * i
        u.mem_write(slot, struct.pack("<I", target))
        stub(target, op, 4 if op == b"Sleep" else 0)
    stub(memset, "clear")
    stub(divide, "divide", 16)
    stub(OWNERS, "owners")
    u.hook_add(UC_HOOK_CODE, observe_boot, begin=boot_return, end=boot_return)
    u.hook_add(UC_HOOK_MEM_WRITE, store, begin=publication, end=publication + 23)

    for row in cases():
        enabled, address, available, pending, phase, code, detail, bound = row
        ip = address if available else 0
        interface = struct.pack("<8xI16x", ip)
        calls.clear()
        writes.clear()
        u.mem_write(publication, bytes(2768))
        # sub_1005C390 supplies the owner flag at +12 and service option at +13.
        u.mem_write(control, struct.pack("<12xBB", 1, enabled))
        u.mem_write(started, bytes(4))
        u.mem_write(stack - 256, b"\xA5" * 256)
        u.reg_write(ECX, control)
        u.reg_write(ESP, stack)
        u.emu_start(INIT, strings, count=128)
        check("interface exit", (u.reg_read(EIP), u.reg_read(ESP)), (strings, stack - 0x90))
        # The omitted block leaves ESP unchanged and reloads the publication into ECX.
        u.reg_write(ECX, publication)
        u.emu_start(owner_check, result, count=256)
        check("initializer exit", (u.reg_read(EIP), u.reg_read(ESP)), (result, stack - 0x90))
        boot_status = int(not (enabled and code)) if bound else 2
        check("calls", calls, ["clear", 98, 228, 98, 47, "divide", 197, 11]
              + [b"Sleep", 11] * pending + ["owners", ("boot", boot_status)])
        check("stores", writes, expected_writes(enabled, ip, code, detail))
        check("interface", u.mem_read(publication + 540, 28), interface)
        flags = u.mem_read(publication, 4)
        started_flag, = struct.unpack("<I", u.mem_read(started, 4))
        outcome = u.reg_read(EAX)
        check("result/start", (outcome, started_flag), (int(boot_status == 1 and not flags[3]), 1))
        # Only observed registers, publication data and call counts go to the comparison.
        stored = struct.unpack("<II", u.mem_read(publication + 16, 8))
        stored_ip, = struct.unpack("<I", u.mem_read(publication + 548, 4))
        yield row, (outcome, started_flag, *flags, *stored, stored_ip, calls.count(11), calls.count(b"Sleep"))


def compare(executable, commands, results):
    output = subprocess.check_output(
        [executable, "--init-batch"], input="\n".join(commands) + "\n", text=True, timeout=30
    ).splitlines()
    if len(output) != len(results):
        raise AssertionError(f"Expected {len(results)} init results, received {len(output)}")
    for index, (command, original, line) in enumerate(zip(commands, results, output), 1):
        fields = line.split()
        if len(fields) != len(FIELDS):
            raise AssertionError(f"Init {index} ({command}) received {len(fields)} fields")
        for name, ref, native in zip(FIELDS, original, fields):
            if str(ref) != native:
                raise AssertionError(f"Init {index} ({command}) {name} original {ref}, native {native!r}")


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
        enabled, address, available, pending, _, _, _, bound = row
        coverage["disabled"] += not enabled
        coverage["unavailable"] += not available
        coverage["zero_ip"] += available and not address
        coverage["link_local"] += available and address & 0xFFFF == 0xFEA9
        coverage["pending"] += pending > 0
        coverage["workspace_failure"] += not bound
        coverage["blocked_with_code_cleared"] += result[5] and not result[6]
    if executable:
        compare(executable, commands, results)
    summary = dict(
        status="passed" if executable else "reference-only", game_sha256=SHA256,
        function=f"0x{INIT:08X}", boot_function=f"0x{BOOT:08X}", owner_stub=f"0x{OWNERS:08X}",
        publication_offsets=(0, 1, 2, 3, 16, 20, 548), interface_range=(540, 567),
        cases=len(results), successful=sum(r[0] for r in results), started=sum(r[1] for r in results),
        blocked=sum(r[5] for r in results), stored_codes=dict(sorted(Counter(r[6] for r in results).items())),
        poll_calls=sum(r[9] for r in results), waits=sum(r[10] for r in results), coverage=coverage,
        limits="Fresh publication with owner supplied. Synthetic interface, clock, boot replies, waits "
               "and workspace binding. String operations omitted. No game process or transport.",
    )
    with report.open("x", encoding="utf8") as file:
        json.dump(summary, file, indent=2)
        file.write("\n")
    print("Service init", summary["status"], len(results), "cases")


if __name__ == "__main__":
    main()

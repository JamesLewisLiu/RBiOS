"""Differential offline check for AVS 2.15.8 local system protocol initialization."""
import argparse
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('dll', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists():
        raise ValueError('Report already exists')
    sys.path.insert(0, str(args.dependencies))
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ESP, UC_X86_REG_EIP

    raw = args.dll.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    assert digest == 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91'
    pe = pefile.PE(data=raw)
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage + 4095) & ~4095)
    u.mem_write(base, pe.get_memory_mapped_image())
    arena, stack, stubs, end = 0x7000000, 0x8000000, 0x9000000, 0x9010000
    for address in (arena, stack, stubs, end):
        u.mem_map(address, 65536)
    config, table, condition = arena, arena + 4096, arena + 8192
    cache = 0x1007c9a4
    imports = {}
    for module in pe.DIRECTORY_ENTRY_IMPORT:
        for symbol in module.imports:
            address = stubs + len(imports) * 16
            imports[address] = symbol.name
            u.mem_write(symbol.address, struct.pack('<I', address))

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def put(p, value):
        u.mem_write(p, struct.pack('<I', value))

    def byte(p):
        return u.mem_read(p, 1)[0]

    calls, order = [], []

    def hook(uc, address, size, data):
        sp = uc.reg_read(UC_X86_REG_ESP)
        pop, value = 4, 0
        if address in imports:
            name = imports[address]
            # Fail closed if any other import (particularly network I/O) is reached.
            counts = {b'WSAStartup': 2, b'CreateMutexA': 3, b'CreateSemaphoreA': 4}
            assert name in counts, name
            calls.append(name)
            pop += 4 * counts[name]
            if name == b'WSAStartup':
                assert get(sp + 4) == 2
            else:
                value = len(calls)
        elif address == 0x10039ce0:
            assert get(sp + 4) == 0x1007bd40
            value = condition
        elif address == 0x100148f0:
            assert [get(sp + i) for i in (4, 8, 12)] == [5, 0x1001bf20, condition]
            value = 0xa0004
        elif address == 0x10011090:
            uc.mem_write(get(sp + 4), bytes([get(sp + 8) & 255]) * get(sp + 12))
        elif address == 0x1003b330:
            definition = get(sp + 4)
            protocol = get(definition + 8)
            # The alias is built directly, without export 156's magic check.
            if protocol != 0x102:
                assert get(definition + 4) == 0x1b55fa1
            assert all(struct.unpack('<19I', uc.mem_read(get(definition), 76)))
            assert get(definition + 12) == 0
            order.append(protocol)
            return
        elif address == 0x1000a780:
            raise AssertionError('Unexpected original fatal logger')
        elif address not in (0x1000a950, 0x1000a980, 0x10022940, 0x100228b0):
            return
        uc.reg_write(UC_X86_REG_EAX, value)
        uc.reg_write(UC_X86_REG_EIP, get(sp))
        uc.reg_write(UC_X86_REG_ESP, sp + pop)

    u.hook_add(UC_HOOK_CODE, hook)
    rng = random.Random(0x1003aec0)
    cases = [(8, 5400, 9, 0)]
    for i, count in enumerate((0, 1, 15, 16, 17, 255, 256, 257, 511, 65535)):
        for mask in range(16):
            expiry = [0, 1, 2, 1024, 5400, 65535, rng.randrange(65536)][i % 7]
            cases.append((count, expiry, mask, rng.choice([0, 1, 255])))
    expected = []
    for count, expiry, flags, log in cases:
        calls.clear()
        order.clear()
        u.mem_write(0x1007c9a0, bytes(1500))
        net = struct.pack('<4HB', 20, 64, expiry, count, log)
        net += bytes(255 if flags & (1 << i) else 0 for i in range(4)) + b'\0'
        u.mem_write(0x1007cef0, net)
        u.mem_write(table, (bytes(24) + b'\xff'*4)*32)
        put(0x1007cf80, table)
        put(0x1007c8d8, 3)
        put(stack + 60000, end)
        u.reg_write(UC_X86_REG_ESP, stack + 60000)
        u.reg_write(UC_X86_REG_EAX, config)
        u.emu_start(0x10014140, end, count=100000)
        assert u.reg_read(UC_X86_REG_EIP) == end and u.reg_read(UC_X86_REG_EAX) == 0
        assert calls == [b'CreateMutexA', b'CreateSemaphoreA', b'WSAStartup']
        assert get(cache + 1344) == 0xa0004
        row = [byte(cache + 1350), get(cache + 1348) & 65535, byte(cache + 1351)]
        index = byte(cache + 1352)
        while index:
            assert 1 <= index <= 16 and len(row) < 19
            record = cache + 84 * (index - 1)
            row.append(byte(record + 16))
            index = byte(record + 18)
        registered = {}
        for i in range(32):
            p = table + i * 28
            if get(p + 24) == 0xffffffff:
                continue
            assert get(p + 24) == 0 and get(p + 20) == 0
            protocol = get(p + 8)
            registered[protocol] = f'{protocol}:{i}:{get(p+16)}'
        assert set(registered) == set(order) and len(order) == len(registered)
        assert get(table) == get(table + 10 * 28)
        row.extend(registered[p] for p in order)
        expected.append(' '.join(map(str, row)))
    commands = [' '.join(map(str, case)) for case in cases]
    actual = subprocess.check_output([str(args.executable), '--network-batch'],
                                     input='\n'.join(commands)+'\n', text=True).splitlines()
    assert len(actual) == len(cases)
    for command, native, original in zip(commands, actual, expected):
        assert native == original, (command, native, original)
    report = {'status': 'passed', 'dll_sha256': digest, 'cases': len(cases),
              'configurations': cases, 'results': expected,
              'limits': 'No external config file. Original network boot, cache setup including condition '
                        'construction and local protocol registration. Synthetic condition slot/descriptor, '
                        'synchronization, logging, memset and Win32 imports. No socket or remote service activity.'}
    args.report.write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print('PASS', len(cases), 'AVS address cache and local protocol registration comparisons')


if __name__ == '__main__':
    main()

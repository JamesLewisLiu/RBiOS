"""Extract boot XRPC metadata offline. Optionally compare a native --rpc-batch dump.

The native fixture takes no input. Print the report's rows in order, using single
spaces, zero-based indices and decimal numbers. Table counts include the all-zero
terminator, whose method index is -1. Excluded methods have no table entry.
"""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys


SHA256 = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
NEW, MODULE_CTOR, METHOD_CTOR = 0x1002F35D, 0x1009F0A0, 0x1009EC30
APPEND_METHOD, ASSEMBLE = 0x100038A0, 0x1009EF30
GETTERS = {0x1009EBC0: 0x1F, 0x1009ED00: 0x1B}
REGISTRY = 0x1249B6A4
ROW_FORMATS = {
    'module': 'index slot module service size methods table_entries would_register',
    'method': 'module_index index name size flag0 flag1 flag2 flag3 excluded',
    'entry': 'module_index index method_index u32_16 u8_20 u8_21 u8_22 u8_23',
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def va(address):
    return f'0x{address:08X}'


class Image:
    def __init__(self, root):
        import capstone
        import pefile

        data = (root / 'modules' / 'reflecbeat.dll').read_bytes()
        require(hashlib.sha256(data).hexdigest() == SHA256, 'Unexpected reflecbeat.dll SHA-256')
        self.pe = pefile.PE(data=data, fast_load=True)
        self.cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.cs.detail = True

    def read(self, address, size):
        return self.pe.get_data(address - self.pe.OPTIONAL_HEADER.ImageBase, size)

    def name(self, address):
        data, end, _ = self.read(address, 256).partition(b'\0')
        require(end and data.replace(b'_', b'').isalnum(), f'Invalid name at {va(address)}')
        return data.decode('ascii')

    def code(self, address, size):
        return self.cs.disasm(self.read(address, size), address)

    def methods(self, register):
        """Decode each new / constructor / virtual +4 / pointer append sequence.

        Only read the literal name and vtable store of out-of-line constructors.
        Never follow a method's +4 initializer or any of its callbacks.
        """
        from capstone import CS_OP_IMM, CS_OP_MEM

        block = []
        for ins in self.code(register, 0x800):
            if ins.mnemonic == 'ret':
                require(not any(i.mnemonic == 'call' for i in block), 'Unpaired method calls')
                return
            block.append(ins)
            if ins.mnemonic != 'call' or ins.operands[0].type != CS_OP_IMM:
                continue
            if ins.operands[0].imm != APPEND_METHOD:
                continue
            calls = [i for i in block if i.mnemonic == 'call']
            alloc, ctor = calls[:2]
            require(alloc.operands[0].imm == NEW and ctor.operands[0].type == CS_OP_IMM
                    and calls[-2].operands[0].type != CS_OP_IMM,
                    f'Unexpected registration sequence at {va(ins.address)}')
            size = next(i.operands[0].imm for i in reversed(block[:block.index(alloc)])
                        if i.mnemonic == 'push' and i.operands[0].type == CS_OP_IMM)
            target = ctor.operands[0].imm
            if target == METHOD_CTOR:
                body = iter(block[block.index(alloc) + 1:])
            else:
                body = self.code(target, 0x80)
            source = None
            for op in body:
                if op.mnemonic == 'push' and op.operands[0].type == CS_OP_IMM:
                    source = op.operands[0].imm
                if op.mnemonic == 'call':
                    require(op.operands[0].imm == METHOD_CTOR and source, 'Missing name constructor')
                    break
            else:
                raise ValueError(f'Missing method constructor at {va(ctor.address)}')
            for op in body:
                if (op.mnemonic == 'mov' and op.operands[0].type == CS_OP_MEM
                        and op.operands[0].mem.disp == 0 and op.operands[1].type == CS_OP_IMM):
                    vtable = op.operands[1].imm
                    break
            else:
                raise ValueError(f'Missing vtable at {va(ctor.address)}')
            getter, = struct.unpack('<I', self.read(vtable + 12, 4))
            require(getter in GETTERS, f'Unknown metadata getter {va(getter)}')
            yield dict(name=self.name(source), size=size, allocation_at=va(alloc.address),
                       constructor=va(target), name_at=va(source), vtable=va(vtable),
                       getter=va(getter), append_at=va(ins.address))
            block = []
        raise ValueError(f'Missing return at {va(register)}')


def extract(image):
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, UC_PROT_READ, UC_PROT_WRITE, UC_PROT_EXEC
    from unicorn.x86_const import (
        UC_X86_REG_EAX as EAX, UC_X86_REG_EBX as EBX, UC_X86_REG_ECX as ECX,
        UC_X86_REG_EDX as EDX, UC_X86_REG_ESP as ESP, UC_X86_REG_EIP as EIP,
    )

    # Copy only the constructor body after SEH setup, the registry loop after
    # handle creation, the table builder and the two constant metadata getters.
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    read, write = u.reg_read, u.reg_write
    build, built = 0x10187C55, 0x10187E56
    dispatch, done = 0x1009F3A2, 0x1009F3EB
    u.mem_map(0x10187000, 0x1000, UC_PROT_READ | UC_PROT_EXEC)
    u.mem_map(0x1009E000, 0x2000, UC_PROT_READ | UC_PROT_EXEC)
    for address, size in [(build, built - build), (dispatch, done - dispatch),
                          (ASSEMBLE, 0x1009F069 - ASSEMBLE), *GETTERS.items()]:
        u.mem_write(address, image.read(address, size))
    u.mem_map(0x10292000, 0x2000, UC_PROT_READ)  # Only the allowed virtual slots below.
    u.mem_map(REGISTRY & ~4095, 4096, UC_PROT_READ | UC_PROT_WRITE)
    u.mem_write(REGISTRY, b'\xff' * 56)
    heap, stack = 0x7000000, 0x8000000
    u.mem_map(heap, 0x20000, UC_PROT_READ | UC_PROT_WRITE)
    u.mem_map(stack, 0x10000, UC_PROT_READ | UC_PROT_WRITE)

    def allocate(size):
        nonlocal heap
        ptr = heap
        heap += (size + 15) & ~15
        require(size > 0 and heap <= 0x7020000, 'Invalid scratch allocation')
        return ptr

    def words(ptr, count=1):
        return struct.unpack(f'<{count}I', u.mem_read(ptr, count * 4))

    def put(ptr, *values):
        u.mem_write(ptr, struct.pack(f'<{len(values)}I', *values))

    def run(start, stop):
        write(ESP, stack + 0xF000)
        u.emu_start(start, stop, count=20000)
        require(read(EIP) == stop, f'Instruction limit near {va(read(EIP))}')

    # The base constructor copies EBX to +4 and the second stack argument to
    # +260. Record both separately even when the two literals compare equal.
    objects = {}
    ctor_calls = {i.address: i.operands[0].imm for i in image.code(build, built - build)
                  if i.mnemonic == 'call'}

    def constructor(uc, pc, length, unused):
        if pc not in ctor_calls:
            return
        sp = read(ESP)
        if ctor_calls[pc] == NEW:
            size, = words(sp)
            ptr = allocate(size)
            objects[ptr] = dict(size=size, allocation_at=va(pc))
        else:
            require(ctor_calls[pc] == MODULE_CTOR, 'Unexpected module constructor')
            ptr, source = words(sp, 2)
            objects[ptr].update(module=image.name(source), service=image.name(read(EBX)),
                                constructor_at=va(pc), module_at=va(source), service_at=va(read(EBX)))
            write(ESP, sp + 8)
        write(EAX, ptr)
        write(EIP, pc + length)

    u.hook_add(UC_HOOK_CODE, constructor, begin=build, end=built - 1)
    run(build, built)
    require(len(objects) == 7, 'Unexpected constructor count')
    modules = []
    for i, ptr in enumerate(objects):
        address, slot = words(REGISTRY + 8 * i, 2)
        require(address == ptr and slot == 0, f'Unexpected registry pair {i}')
        vt, = words(ptr)
        slots = image.read(vt + 8, 8)
        register, assemble = struct.unpack('<II', slots)
        require(assemble == ASSEMBLE, 'Unexpected table builder')
        u.mem_write(vt + 8, slots)
        methods = list(image.methods(register))
        modules.append(dict(index=i, slot=slot, **objects[ptr], vtable=va(vt),
                            register=va(register), assemble=va(assemble),
                            methods=methods, table=[], would_register=False))

    # Materialize only method headers and vector spans in the private heap.
    # The +8 call site consumes the static list. The +12 call runs original x86.
    current = method_index = -1
    module = obj = table = None
    pointers = []

    def metadata(uc, pc, length, unused):
        nonlocal current, method_index, pointers, module, obj, table
        if pc == 0x1009F3B5:  # No service handles or service globals.
            write(ECX, 1)
        elif pc == 0x1009F3C9:
            current += 1
            module, obj = modules[current], read(ECX)
            require(obj == words(REGISTRY + 8 * current)[0] and read(EAX) == int(module['register'], 16),
                    'Unexpected +8 dispatch')
            pointers = []
            for method in module['methods']:
                ptr = allocate(method['size'])
                vt = int(method['vtable'], 16)
                put(ptr, vt)
                put(vt + 12, int(method['getter'], 16))
                u.mem_write(ptr + 4, method['name'].encode('ascii') + b'\0')
                pointers.append(ptr)
            method_index = -1
            start = allocate(4 * len(pointers))
            put(start, *pointers)
            put(obj + 532, start, start + len(pointers) * 4)
            table = allocate(28 * (1 + len(pointers)))
            put(obj + 556, table, table)
        elif pc == 0x1009F3D2:
            require(read(EAX) == ASSEMBLE and read(ECX) == obj, 'Unexpected +12 dispatch')
            return
        elif pc == 0x1009EF66:  # Vector subscript, index in EBX.
            method_index += 1
            require(read(EBX) == method_index and read(EAX) == obj + 520, 'Method order changed')
            write(EAX, words(obj + 532)[0] + 4 * method_index)
        elif pc == 0x1009EF79:
            require(read(EDX) in GETTERS and read(ECX) == pointers[method_index], 'Unexpected getter')
            return
        elif pc == 0x1009EF7B:
            flags = words(read(ESP) + 0x14, 4)
            module['methods'][method_index].update(flags=list(flags), excluded=flags[3] == 1)
            return
        elif pc in (0x1009EFD7, 0x1009F013):  # Capture the 28 bytes passed to vector append.
            vector, source = words(read(ESP), 2)
            require(vector == obj + 544, 'Unexpected table vector')
            raw = bytes(u.mem_read(source, 28))
            name, field16, *flags = struct.unpack('<I12xI4B4x', raw)
            if pc == 0x1009F013:
                require(raw == bytes(28), 'Nonzero terminator')
                index = -1
            else:
                require(name == pointers[method_index] + 4 and raw[24:] == bytes(4), 'Invalid entry layout')
                f0, f1, f2, _ = module['methods'][method_index]['flags']
                require(field16 == f0 and flags == [1, f1 & 255, int(f2 != 0), 0],
                        'Table fields disagree with method metadata')
                index = method_index
            module['table'].append(dict(method_index=index, u32_16=field16, bytes_20_23=flags))
            end, = words(vector + 16)
            u.mem_write(end, raw)
            put(vector + 16, end + 28)
            write(ESP, read(ESP) + 8)
        elif pc == 0x1009F036:
            write(EAX, table)
        elif pc == 0x1009F049:  # Observe arguments only. Never resolve or call the import.
            require(words(read(ESP), 4) == (obj + 260, obj + 4, 0, table), 'Unexpected table arguments')
            module['would_register'] = True
            write(EAX, 0)
        else:
            return
        write(EIP, pc + length)

    u.hook_add(UC_HOOK_CODE, metadata, begin=ASSEMBLE, end=done - 1)
    run(dispatch, done)
    require(current == 6 and read(EAX) & 255 == 1, 'Incomplete dispatch')
    for module in modules:
        included = [i for i, method in enumerate(module['methods']) if not method['excluded']]
        require([r['method_index'] for r in module['table']] == included + [-1]
                and module['would_register'] == bool(included), 'Inconsistent table membership')
    return modules


def rows(modules):
    for m in modules:
        i = m['index']
        yield ('module', i, m['slot'], m['module'], m['service'], m['size'],
               len(m['methods']), len(m['table']), int(m['would_register']))
        for j, method in enumerate(m['methods']):
            yield ('method', i, j, method['name'], method['size'], *method['flags'], int(method['excluded']))
        for j, entry in enumerate(m['table']):
            yield ('entry', i, j, entry['method_index'], entry['u32_16'], *entry['bytes_20_23'])


def compare(executable, expected):
    actual = subprocess.run([str(executable.resolve()), '--rpc-batch'], stdin=subprocess.DEVNULL,
                            capture_output=True, text=True, check=True, timeout=15).stdout.splitlines()
    require(len(actual) == len(expected), f'Expected {len(expected)} rows, got {len(actual)}')
    for i, (ref, native) in enumerate(zip(expected, actual), 1):
        require(ref == native, f'Row {i} expected {ref!r}, got {native!r}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    parser.add_argument('--executable', type=Path, help='Native fixture only. Omit for reference extraction.')
    args = parser.parse_args()
    root = args.game_root.resolve()
    require(not args.report.exists() and not args.report.resolve().is_relative_to(root),
            'Use a fresh report outside the game root')
    sys.path.insert(0, str(args.dependencies.resolve()))
    modules = extract(Image(root))
    expected = [' '.join(map(str, fields)) for fields in rows(modules)]
    if args.executable:
        require(not args.executable.resolve().is_relative_to(root), 'Use the native fixture outside the game root')
        compare(args.executable, expected)
    counts = dict(modules=len(modules), methods=sum(len(m['methods']) for m in modules),
                  excluded=sum(d['excluded'] for m in modules for d in m['methods']),
                  entries=sum(len(m['table']) - 1 for m in modules),
                  terminators=len(modules), would_register=sum(m['would_register'] for m in modules),
                  rows=len(expected))
    report = dict(status='passed' if args.executable else 'reference', hashes={'reflecbeat.dll': SHA256},
                  counts=counts, constructors=va(0x10187C30), dispatch=va(0x1009F360),
                  layout=dict(registry=va(REGISTRY), registry_stride=8, module_constructor=va(MODULE_CTOR),
                              service=4, module=260, method_name=4, method_vector=520, table_vector=544,
                              entry_size=28, exclusion='flag3 == 1', terminator_method_index=-1,
                              u32_16='flag0', bytes_20_23=['1', 'flag1 & 255', 'flag2 != 0', '0']),
                  limits='Successful allocations and synthetic handles only. Static +8 metadata, isolated '
                         '+12 assembly and constant getters. No method initializers, callbacks or external calls.',
                  modules=modules, row_formats=ROW_FORMATS, rows=expected)
    with args.report.open('x', encoding='utf8', newline='\n') as file:
        json.dump(report, file, indent=2)
        file.write('\n')
    print('Game XRPC', report['status'], counts)


if __name__ == '__main__':
    main()

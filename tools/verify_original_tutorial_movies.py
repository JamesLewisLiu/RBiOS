"""Compare scene 27 movie creation requests before the AFP allocator."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ECX, UC_X86_REG_EIP, UC_X86_REG_ESI, UC_X86_REG_ESP
from verify_original_guest import DIGEST


def trace(image):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    base, stack, end = 0x20000000, 0x2000f000, 0x1015e47a
    cpu.mem_map(base, 0x10000)
    requests = []

    def intercept(u, address, size, context):
        if address != 0x10067130:
            return
        sp = u.reg_read(UC_X86_REG_ESP)
        count, = struct.unpack('<I', u.mem_read(sp+4, 4))
        package, name, layer, option = struct.unpack('<4I', u.mem_read(u.reg_read(UC_X86_REG_ESI), 16))
        symbol = bytes(u.mem_read(name, 64)).split(bytes(1))[0].decode('ascii')
        requests.append(f'{count} {package} {symbol} {layer} {option}')
        # Skip only allocation and per-instance virtual calls.
        u.reg_write(UC_X86_REG_ESP, sp+8)
        u.reg_write(UC_X86_REG_EIP, 0x10164b44)

    cpu.hook_add(UC_HOOK_CODE, intercept)
    for options in [(0, 1, 0, 0), (1, 0, 1, 2)]:
        cpu.mem_write(base, bytes(0x394))
        cpu.mem_write(base+4096, struct.pack('<4I', *options))
        cpu.mem_write(stack, struct.pack('<II', end, base+4096))
        cpu.reg_write(UC_X86_REG_ECX, base)
        cpu.reg_write(UC_X86_REG_ESP, stack)
        cpu.emu_start(0x10164a10, end, count=5000)
        if cpu.reg_read(UC_X86_REG_EIP) != end or int.from_bytes(cpu.mem_read(base+0x38c,4),'little') != 844:
            raise RuntimeError('Incomplete movie pool initialization')
    return requests


if __name__ == '__main__':
    module = Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(module).hexdigest() != DIGEST:
        raise ValueError('Unexpected game module')
    expected = trace(pefile.PE(data=module, fast_load=True).get_memory_mapped_image())
    actual = subprocess.check_output([sys.argv[2], '--resolved'], text=True).splitlines()
    if len(expected) != 74 or expected != actual:
        raise RuntimeError('Tutorial movie creation requests differ')
    print('PASS 74 tutorial movie creation requests')

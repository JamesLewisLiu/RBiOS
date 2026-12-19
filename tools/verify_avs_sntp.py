"""Compare offline AVS SNTP configuration and clock arithmetic to the supplied DLL."""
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
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EDX, UC_X86_REG_ECX, UC_X86_REG_ESP, UC_X86_REG_EIP

    raw = args.dll.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    assert digest == 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91'
    pe = pefile.PE(data=raw)
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095)
    u.mem_write(base, pe.get_memory_mapped_image())
    arena, stack, end = 0x7000000, 0x8000000, 0x9000000
    for addr in (arena, stack, end):
        u.mem_map(addr, 65536)
    state = {}

    def read32(p): return struct.unpack('<I', u.mem_read(p, 4))[0]
    def read64(p): return struct.unpack('<Q', u.mem_read(p, 8))[0]
    def string(p): return bytes(u.mem_read(p, 80)).split(b'\0', 1)[0].decode('ascii')

    def hook(uc, address, size, data):
        sp = uc.reg_read(UC_X86_REG_ESP)
        out = 0
        if address == 0x10011090:
            uc.mem_write(read32(sp+4),bytes([read32(sp+8)&255])*read32(sp+12))
        elif address == 0x1000c8d0:  # Typed property read boundary.
            key = string(read32(sp+12))
            value = state['properties'][key]
            width = read32(sp+24)
            assert width == (1 if key in ('ea_on','adjust') else 4)
            if value < 0:
                out = -1
            else:
                uc.mem_write(read32(sp+20),value.to_bytes(width,'little'))
                out = width
        elif address == 0x1000cc40:
            assert string(read32(sp+12)) == 'servers/addr'
            out = 1 if state['count'] else 0
        elif address == 0x1000d490:
            assert read32(sp+8) == 11 and read32(sp+16) == 80
            uc.mem_write(read32(sp+12), bytes([96+read32(sp+4),0]))
            out = 2
        elif address == 0x1000c030:
            assert read32(sp+8) == 7
            index = read32(sp+4)
            out = index + 1 if index < state['count'] else 0
        elif address == 0x10011d30:
            name = string(read32(sp+4))
            assert read32(sp+12) == 1
            identity = ord(name)-96 if len(name) == 1 else {'ntp.eamuse.konami.com':101,'ntp.nict.jp':102}[name]
            if state['hits'] & (1 << state['attempts']):
                uc.mem_write(read32(sp+8),struct.pack('<I',identity))
                out = 1
            state['attempts'] += 1
        elif address == 0x1002afd0:
            assert read32(sp+4) == 872 and read32(sp+8) == 0
            out = arena + 4096
        elif address == 0x10016940:
            assert read32(sp+4) == 1
            out = 0x1e0004
        elif address == 0x10016760:
            assert [read32(sp+i) for i in [4,8,12]] == [0x1e0004,0,0]
        elif address == 0x100168a0:
            assert read32(sp+16) == 8
            state['timeouts'].append((read32(sp+8),read64(read32(sp+12))))
        elif address == 0x10022ab0:
            state['mutexes'] += 1
            out = 0x60000 + state['mutexes']
        elif address == 0x10013570:
            out = 0  # Absent backup; the native suite covers both paths.
        elif address == 0x1001a7d0:
            assert [read32(sp+i) for i in (4,8,12,16)] == [0x100120b0,0,4096,1]
            out = 0x40005
        elif address == 0x10019550:
            assert read32(sp+4) == 5
            state['bindings'].append((read32(sp+8),read32(sp+12)))
        elif address == 0x100194c0:
            index = read32(sp+4)
            assert index in (5,6)
            out = state['tick'] if index == 6 else 1234567890000
            uc.reg_write(UC_X86_REG_EDX, out >> 32)
        elif address == 0x1000a780:
            raise AssertionError('Original fatal handler reached')
        elif address not in (0x1000a920,0x1000a950,0x1000a980):
            return
        uc.reg_write(UC_X86_REG_EAX, out & 0xffffffff)
        uc.reg_write(UC_X86_REG_EIP, read32(sp))
        uc.reg_write(UC_X86_REG_ESP, sp+4)

    def run(start, eax=0, edx=0):
        sp = stack+60000
        u.mem_write(sp,struct.pack('<II',end,arena))
        for reg,v in [(UC_X86_REG_ESP,sp),(UC_X86_REG_EAX,eax),(UC_X86_REG_EDX,edx),(UC_X86_REG_ECX,0)]:
            u.reg_write(reg,v)
        u.emu_start(start,end,count=50000)
        assert u.reg_read(UC_X86_REG_EIP) == end

    u.hook_add(UC_HOOK_CODE,hook)
    commands, expected = [], []
    rng = random.Random(0x10012f40)
    keys = ['ea_on','adjust','recv_timeout','retry_interval1','retry_interval2','interval']
    for ea in (-1,0,1):
        for count in range(7):
            for hits in (0,1,2,3,7,9,30,63,127,255):
                values = [ea,rng.choice([-1,0,1])] + [rng.choice([-1,0,1,599,600,601,0xffffffff,rng.getrandbits(32)]) for _ in range(4)]
                state.update(properties=dict(zip(keys,values)),hits=hits,count=count,attempts=0,
                             timeouts=[],mutexes=0,tick=123456,bindings=[])
                run(0x10012f40)
                assert state['mutexes'] == 2 and state['bindings'] == [(1,0x10012de0),(3,0x10012da0)]
                assert state['timeouts'] == [(i, read32(0x1007b310)) for i in (2,3)]
                assert read64(0x1007b2f8) == state['tick'] and read64(0x1007b300) == read64(0x1007b308) == 1234567890000
                resolved = read32(0x1007b2d8)
                fields = [u.mem_read(0x1007b2ed,1)[0],u.mem_read(0x1007b2ec,1)[0]]
                fields += [read64(0x1007b310+8*i) for i in range(4)] + [state['attempts'],resolved]
                fields += [read32(0x1007b2dc+4*i) for i in range(resolved)]
                commands.append('C '+' '.join(map(str,values[:2]+[hits,count]+values[2:])))
                expected.append(' '.join(map(str,fields)))
    configurations = len(commands)
    times = [(100,1000,900,130),(100,1000,1100,130),(0,0,0,0),(2**64-1,7,17,12)]
    times.extend(tuple(rng.getrandbits(64) for _ in range(4)) for _ in range(1024))
    for initial,target,adjusted,tick in times:
        u.mem_write(0x1007b2f8,struct.pack('<QQQ',initial,target,adjusted))
        state['tick'] = tick
        run(0x10012890,arena,arena+8)
        commands.append(f'T {initial} {target} {adjusted} {tick}')
        expected.append(f'{read64(arena)} {read64(arena+8)}')
    result = subprocess.check_output([str(args.executable),'--batch'],input='\n'.join(commands)+'\n',text=True).splitlines()
    assert len(result) == len(commands)
    for command,actual,reference in zip(commands,result,expected):
        assert actual == reference,(command,actual,reference)
    report = {'status':'passed','dll_sha256':digest,'configurations':configurations,'clock_pairs':len(times),
              'limits':'Unmodified 10012F40 and 10012890 decisions. Isolated typed properties, address lookup, logging, memset, allocation, socket and mutex calls, absent backup, time sources, task admission and clock installation. No DNS, peer, send or host clock change.'}
    args.report.write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
    print(f'PASS {configurations} original SNTP startup cases and {len(times)} clock pairs')


if __name__ == '__main__':
    main()

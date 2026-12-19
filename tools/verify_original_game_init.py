"""Check MBR dll_entry_init control flow with synthetic cabinet and AVS inputs, offline."""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists():
        raise ValueError('Report already exists')
    if any(args.report.resolve().is_relative_to((args.game_root / name).resolve())
           for name in ('data', 'modules', 'prop', 'dev')):
        raise ValueError('Report would overlap original inputs')
    sys.path.insert(0, str(args.dependencies))
    import pefile
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_ESP, UC_X86_REG_EIP
    raw = (args.game_root / 'modules/reflecbeat.dll').read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    assert digest == 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
    pe = pefile.PE(data=raw)
    image = pe.get_memory_mapped_image()
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(base, (len(image) + 4095) & ~4095)
    u.mem_write(base, image)
    stack, sid, imports, end = 0x60040000, 0x60042000, 0x60044000, 0x6004f000
    u.mem_map(0x60000000, 0x50000)
    u.mem_write(sid, b'MBRJAA2019121100\0')
    services = {}
    names = {0x10189718:'strcmp', 0x10189638:'env', 0x101896d4:'document', 0x101896d0:'find',
             0x10189770:'log', 0x101896cc:'copy', 0x10189738:'free', 0x10189768:'open',
             0x10189754:'create', 0x10189750:'read', 0x1018974c:'flags', 0x10189748:'refer',
             0x10189734:'flush', 0x1018975c:'close'}
    for i, (iat, name) in enumerate(names.items()):
        target = imports + 16*i
        u.mem_write(iat, struct.pack('<I',target))
        services[target] = name
    services.update({0x100307fe:'strcpy',0x1002fafa:'memcpy',0x10033a90:'memset'})
    state = {}

    def word(p): return struct.unpack('<I',u.mem_read(p,4))[0]
    def string(p): return bytes(u.mem_read(p,128)).split(b'\0',1)[0]

    def hook(uc, addr, size, data):
        if addr in (0x1005b580,0x100b2bd0,0x101686d0):
            state['order'].append(addr)
        if addr == 0x1016898d:
            state['rebuilt'] = uc.reg_read(UC_X86_REG_EAX) & 255
        if addr == 0x1016899d:
            state['aps'] = uc.reg_read(UC_X86_REG_EAX) & 255
        if addr not in services:
            return
        name = services[addr]
        sp = uc.reg_read(UC_X86_REG_ESP)
        a,b,c,d,e,f = [word(sp+4*i) for i in range(1,7)]
        result = 0
        if name == 'strcmp':
            result = int(string(a) != string(b))
        elif name == 'strcpy':
            value = string(c) + b'\0'
            assert len(value) <= b
            uc.mem_write(a,value)
        elif name == 'memcpy':
            assert d <= b
            uc.mem_write(a,bytes(uc.mem_read(c,d)))
        elif name == 'memset':
            uc.mem_write(a,bytes([b & 255])*c)
            result = a
        elif name == 'env':
            assert string(a) == b'/env/profile/account_id' and c == 32
            if state['account']:
                uc.mem_write(b,b'fixture-private\0')
                result = 16
            else:
                result = -1
        elif name == 'document':
            assert b == 17 and d == 24576
            result = {b'/dev/nvram/ea3-config.xml':1,b'/dev/nvram/eacoin.xml':2}[string(a)]
        elif name == 'find':
            assert string(c) == {1:b'/ea3/pos/coin/mode_reflesia',2:b'/opt/eacoin/game/nstart'}[a]
            result = int(not state['markers'][a-1])
        elif name == 'copy':
            source, dest = string(a), string(b)
            idx = {b'/prop/defaults/ea3-config.xml':0,b'/prop/defaults/eacoin.xml':1}[source]
            assert dest == source.replace(b'/prop/defaults/', b'/dev/nvram/')
            if state['markers'][idx] == 1:
                state['copies'] += 1
            else:
                result = -1
        elif name == 'open':
            assert string(a) == b'/dev/nvram/ea3-config.xml' and b == 3 and c == 420
            result = 7
        elif name == 'create':
            assert a == 23 and c == 65536
            result = 8
        elif name == 'read':
            assert a == 8 and d == 7
        elif name == 'flags':
            assert (a,b,c) == (8,7,16)
        elif name == 'refer':
            assert string(c) == b'/ea3/option/apsmanager' and d == 3 and f == 1
            uc.mem_write(e,b'\0')
            result = 1
        elif name in ('close','flush'):
            assert a == 7
            state['close'].append(name)
        elif name not in ('free','log'):
            raise AssertionError('Unexpected AVS service')
        uc.reg_write(UC_X86_REG_EAX,result & 0xffffffff)
        uc.reg_write(UC_X86_REG_EIP,word(sp))
        uc.reg_write(UC_X86_REG_ESP,sp+4)

    u.hook_add(UC_HOOK_CODE,hook)
    rows, expected = [], []
    for ea3,coin,account in itertools.product(range(3),range(3),range(2)):
        state.update(markers=(ea3,coin),account=account,copies=0,order=[],close=[])
        u.mem_write(0x124757d0,bytes(32))
        u.mem_write(stack,struct.pack('<III',end,sid,0))
        u.reg_write(UC_X86_REG_ESP,stack)
        u.emu_start(0x10168840,end,count=200000)
        assert u.reg_read(UC_X86_REG_EIP) == end
        assert state['order'] == [0x1005b580,0x100b2bd0,0x101686d0]
        assert state['close'] == ['flush','close']
        assert string(0x124757d0) == (b'fixture-private' if account else b'-'*24)
        rows.append(f'{ea3} {coin} {account}')
        result = u.reg_read(UC_X86_REG_EAX) & 255
        expected.append(f"{result} {account} {state['rebuilt']} {state['copies']} {state['aps']}")
    actual = subprocess.check_output([str(args.executable),'--init-batch'],input='\n'.join(rows)+'\n',text=True).splitlines()
    assert actual == expected, [(key,a,e) for key,a,e in zip(rows,actual,expected) if a!=e]
    args.report.write_text(json.dumps({'status':'passed','cases':len(rows),'dll_sha256':digest,
        'limits':'Full MBR JAA entry instructions with synthetic CRT and AVS property, file and environment operations. Native isolated cabinet fixtures use binary properties. Only the matching APS branch is covered. No EA3 or game main loop.'},indent=2)+'\n',encoding='utf-8')
    print('PASS',len(rows),'original game entry and cabinet marker comparisons')


if __name__ == '__main__':
    main()

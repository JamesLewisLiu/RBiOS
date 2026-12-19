"""Compare original AVS startup order, arena cursor and descriptor identities."""
import argparse,hashlib,json,random,struct,subprocess,sys
from pathlib import Path

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['dll','dependencies','executable','report']:p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    if a.report.exists():raise ValueError('Report already exists')
    sys.path.insert(0,str(a.dependencies))
    import pefile
    from unicorn import Uc,UC_ARCH_X86,UC_MODE_32,UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_ESP,UC_X86_REG_EIP,UC_X86_REG_EAX,UC_X86_REG_EDX,UC_X86_REG_ECX
    raw=a.dll.read_bytes();digest=hashlib.sha256(raw).hexdigest()
    assert digest=='d062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91'
    pe=pefile.PE(data=raw);base=pe.OPTIONAL_HEADER.ImageBase
    u=Uc(UC_ARCH_X86,UC_MODE_32);u.mem_map(base,(pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);u.mem_write(base,pe.get_memory_mapped_image())
    arena,stack,end=0x7000000,0x8000000,0x9000000
    standard = 0x6000000
    u.mem_map(standard,0x100000)
    u.mem_map(arena,0x800000)
    for address in [stack,end]:u.mem_map(address,65536)
    def put(address,value):u.mem_write(address,struct.pack('<I',value&0xffffffff))
    def get(address):return struct.unpack('<I',u.mem_read(address,4))[0]
    imports={b'GetStdHandle':(1,3),b'InitializeCriticalSectionAndSpinCount':(2,1),b'CreateMutexA':(3,1),b'CreateSemaphoreA':(4,2),b'CloseHandle':(1,1),b'EnterCriticalSection':(1,0),b'LeaveCriticalSection':(1,0)}
    stubs={}
    for module in pe.DIRECTORY_ENTRY_IMPORT:
        for imp in module.imports:
            if imp.name in imports:
                target=end+16+len(stubs)*16;stubs[target]=imports[imp.name];put(imp.address,target)
    # Native main registration is a platform boundary in this oracle. Its
    # known public type-2 binding still executes original descriptor allocate.
    mainStub=end+512;mainToken=end+1024
    code=b'\x68'+struct.pack('<I',arena+0x700000)+b'\x6a\x00\x6a\x02\xe8'
    code+=struct.pack('<i',0x100148f0-(mainStub+len(code)+4))
    code+=b'\x83\xc4\x0c\xa3'+struct.pack('<I',mainToken)+b'\xc3'
    u.mem_write(mainStub,code)
    ordered=[0x10015110,0x10029410,0x10039530,0x1001abc0,0x10041e40,0x10022b80,0x1000ec00,0x10018b60,0x10019470,0x1001bf70,0x10040700,0x100150e0,0x1001aa40,0x10022cd0]
    ordered += [0x10043780,0x1002c610,0x10043620,0x1002d0e0,0x100428e0,0x1002d640,
                0x10011fb0,0x1003aff0,0x1003b4d0,0x1003a7f0,0x1002b080,
                0x10013d50,0x100436b0,0x10005fe0,0x10013dc0,0x10019830]
    trace=[];wrapperStarts=[];cursor=net=heap=workerSupply=0
    streamTokens=[];requests=[]
    def hook(uc,address,size,data):
        nonlocal cursor,net,heap,workerSupply
        sp=uc.reg_read(UC_X86_REG_ESP);pop=4;result=0
        if address in ordered:trace.append(address)
        if address==0x10022cd0:cursor=get(sp+4)
        if address==0x10011fb0:net=get(sp+4)
        if address==0x1002b080:heap=get(sp+4)
        if address==0x10015490 and get(sp+4) in range(0x180000,0x180003):streamTokens.append(get(sp+4))
        if address==0x1002ae30:requests.append(get(sp+4))
        if address==0x10039d20:wrapperStarts.append((get(sp+8),get(sp+12),get(sp+16)));return
        if address in stubs:
            arguments,result=stubs[address];pop+=arguments*4
        elif address==0x10011090:uc.mem_write(get(sp+4),bytes([get(sp+8)&255])*get(sp+12))
        elif address==0x10040e50:result=28800 # platform clock and repeating alarm tested natively
        elif address==0x10039570:result=2
        elif address==0x10041e40:workerSupply=get(sp+8);result=get(sp+4)
        elif address==0x1001aa40:uc.reg_write(UC_X86_REG_EIP,mainStub);return
        elif address==0x1000a780:raise AssertionError('Original fatal handler reached')
        elif address not in [0x1000a950,0x1000a980,0x100395f0,0x10041090,0x10041990,
                             0x100411b0,0x100417c0,0x10041580,0x100414c0,
                             0x100399f0,0x10022940,0x100228b0]:return
        uc.reg_write(UC_X86_REG_EAX,result);uc.reg_write(UC_X86_REG_EIP,get(sp));uc.reg_write(UC_X86_REG_ESP,sp+pop)
    u.hook_add(UC_HOOK_CODE,hook)
    rng=random.Random(0x13bc0)
    cases = [[20,1,7,1,1,1,1,1,1,1,1,1,0,1,0,-86400,0],
             [21,2,8,4,5,6,7,8,8,16,4,32,4,16,32,86399,1],
             [2048,50,250,32,32,50,32,16,8,500,4,256,4,20,64,2147483647,0]]
    for i in range(32):
        cases.append([rng.randrange(20,129),rng.randrange(1,9),rng.randrange(7,33)] +
                     [rng.randrange(1,33) for _ in range(9)] +
                     [rng.randrange(65536),rng.randrange(65536),rng.randrange(65),
                      rng.choice([-2147483648,-86399,0,86400,rng.randrange(-86399,86400)]),i%2])
    commands=[];expected=[];residues=set();details=[]
    for values in cases:
        threads=values[1]
        config=arena+0x710000;u.mem_write(config,bytes(2528));put(config+96,4096);put(config+100,131072);put(config+80,65536)
        put(config+72,3);put(config+120,2)
        fields=[68,104,106,108,110,112,114,116,128,130,132,134,136,1988,1990]
        for offset,value in zip(fields,values):u.mem_write(config+offset,struct.pack('<H',value))
        put(config+2260,values[-2]);put(0x1007b364,values[-1]);u.mem_write(config+2272,b'/dev/nvram/clock.xml\0')
        trace.clear();wrapperStarts.clear();streamTokens.clear();requests.clear();put(mainToken,0)
        put(0x1007b5d0,0)
        sp=stack+60000
        for start,eax,edx,ecx in [(0x10013bc0,config,arena,arena+0x600000),
                                  (0x10013d50,standard,0x100000,0),(0x10013dc0,config,0,0)]:
            put(sp,end)
            for register,value in [(UC_X86_REG_ESP,sp),(UC_X86_REG_EAX,eax),(UC_X86_REG_EDX,edx),(UC_X86_REG_ECX,ecx)]:
                u.reg_write(register,value)
            try:u.emu_start(start,end,count=3000000)
            except Exception as error:raise RuntimeError(f'Emulation stopped at {u.reg_read(UC_X86_REG_EIP):08X}; stages {[hex(x) for x in trace]}') from error
            assert u.reg_read(UC_X86_REG_EIP)==end
        assert trace==ordered,[hex(x) for x in trace]
        assert workerSupply==threads*72+331
        assert len(wrapperStarts)==6
        residue=wrapperStarts[1][0]&15;residues.add(residue)
        assert residue in [4,12] and all(start&15==residue for start,_,_ in wrapperStarts[1:])
        assert streamTokens==[0x180000,0x180001,0x180002],streamTokens
        assert requests==[24,10,284,284,284,3320],requests
        assert bytes(u.mem_read(0x1007bdc0,2))==b'/\0'
        assert get(0x1007c6c4)==values[12]
        assert bytes(u.mem_read(0x1007bec0,2048))==bytes(2048)
        assert bytes(u.mem_read(0x1007cef0,14))==bytes(u.mem_read(config+1988,14))
        assert bytes(u.mem_read(net,896))==(bytes(24)+b'\xff'*4)*32
        assert get(0x1007b298)==1103515245
        tokens=[get(i) for i in [0x1007b5d0,mainToken,0x1007d440,0x1007d0a4,0x1007c6c0,0x1007d0a0,
                                  0x1007c6e0,0x1007cf84,0x1007c998,0x1007c994,0x1007bda4,0x1007b29c]]
        result=[cursor-arena,net-cursor,heap-arena]+tokens+[get(heap+4)//64,get(heap+40),get(standard+4)//16,
                get(standard+40),get(heap+52)*64,struct.unpack('<i',u.mem_read(0x1007b648,4))[0]]
        commands.append(' '.join(map(str,values)));expected.append(' '.join(map(str,result)))
        details.append({'configuration':values,'result':result,'worker_cursor_mod16':residue})
    actual=subprocess.check_output([str(a.executable),'--boot-batch'],input='\n'.join(commands)+'\n',text=True).splitlines()
    assert len(actual)==len(expected),(len(actual),len(expected),actual)
    for command,x,y in zip(commands,actual,expected):assert x==y,(command,x,y)
    a.report.write_text(json.dumps({'status':'passed','cases':len(cases),'dll_sha256':digest,
        'ordered_functions':[f'{address:08X}' for address in ordered],
        'worker_cursor_mod16':sorted(residues),'cases_detail':details,
        'limits':'Original 13BC0, 13D50 and 13DC0 called separately. OS worker start, TLS/priority, platform clocks and time alarm, mutex primitives, logging and memset are boundaries. The main stub uses original type-2 allocation. No backend registration, mounting, socket traffic, EA3 or game execution.'},indent=2)+'\n',encoding='utf-8')
    print('PASS',len(cases),'original AVS boot order, pools, both heaps, environment and clock settings')
if __name__=='__main__':main()

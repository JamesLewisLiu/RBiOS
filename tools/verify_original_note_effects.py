"""Compare the five note effect queues against the supplied MBR PE in isolated memory."""

from original_score_fixture import ROOT, scratch, stack, end, put, u, word
import struct
import subprocess
import sys

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EDX as DX,
    UC_X86_REG_ESP as SP, UC_X86_REG_EIP as IP, UC_X86_REG_FPCW as CW,
)

pool = scratch + 0x1000
actor, table, producer, sprite, request = [scratch + i*0x1000 for i in range(9, 14)]
draw = end + 0x300
records, commands, expected = [], [], []
drawing = False
snapshot = None


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def bits(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]


def call(pc, *args, ecx=0, eax=0, edx=0):
    sp = stack + 60000
    u.mem_write(sp, word(end) + b''.join(word(a) for a in args))
    for reg, value in ((SP, sp), (AX, eax), (CX, ecx), (DX, edx), (CW, 0x027f)):
        u.reg_write(reg, value)
    u.emu_start(pc, end, count=300000)
    assert u.reg_read(IP) == end


def capture(cpu, address, size, _):
    sp = cpu.reg_read(SP)
    args = [read(sp+4+4*i) for i in range(6)]
    result = count = 0
    if address == draw:
        # 10157BB0 clears all counts before drawing the child actors.
        if cpu.reg_read(CX) == actor:
            assert not any(u.mem_read(pool+25640,20))
            u.mem_write(pool+40,snapshot)
    elif address == 0x1002AC30:
        count = 6
        if drawing:
            texture = bytes(u.mem_read(args[0],64)).split(b'\0')[0].decode('ascii')
            records.append(dict(texture=texture,alpha=args[3],layer=args[4],blend=args[5]))
            result = sprite
    else:
        assert cpu.reg_read(CX) == sprite
        slot = address-end-0x500
        count = {28:2,32:1,36:2,88:2}[slot]
        records[-1][slot] = args[:count]
    cpu.reg_write(AX,result)
    cpu.reg_write(IP,read(sp))
    cpu.reg_write(SP,sp+4+count*4)


def initialize():
    put(0x1247929C,pool)
    put(pool+4,actor)
    put(pool+20,actor+128)
    put(pool+36,actor+64)
    put(actor,table)
    put(actor+64,table)
    put(table+16,draw)
    put(sprite,table)
    for pc in (draw,0x1002AC30):
        u.hook_add(UC_HOOK_CODE,capture,begin=pc,end=pc)
    for slot in (28,32,36,88):
        pc = end+0x500+slot
        put(table+slot,pc)
        u.hook_add(UC_HOOK_CODE,capture,begin=pc,end=pc)


def frame(classic, limit):
    global drawing, snapshot
    commands.append(f'R {classic}')
    u.mem_write(pool+25640,bytes(20))
    put(pool+32,classic)
    records.clear()
    for i in range(limit):
        x, y = 310+i, 515-i
        scale = (0.75, 1., 0.5)[i%3]
        alpha = (0.25, 1., 0.875, 0.5)[i%4]
        tick = i-42
        for group in (2, 0, 1):
            # 10155A00 reaches the queued sprite path with no dynamic
            # replacement movie. Ignore its unrelated base sprite draw.
            u.mem_write(producer, bytes(256))
            put(producer+12,1+(256 if group else 0))
            put(producer+20,int(group==2))
            put(producer+36,producer+256)
            put(producer+56,classic)
            call(0x10155A00,x,y,tick,0,bits(scale),bits(alpha),bits(1.),40,ecx=producer)
            commands.append(f'H {group} {x} {y} {alpha} {scale} {tick}')
            if i%4 == 0:
                # 10156D40 initializes centered markers for Switch caps.
                call(0x10005840,ecx=request)
                for offset, value in ((0,x+3),(4,y+4),(12,bits(scale)),(16,bits(scale)),(20,bits(alpha))):
                    put(request+offset,value)
                call(0x101576F0,request,eax=group,edx=pool)
                commands.append(f'M {group} {x+3} {y+4} {alpha} {scale} {tick}')
        for color in (1,0):
            dx,dy = ((0,35),(0,36),(0,-46),(36,0),(-48,36),(50,130),(500,-324))[i%7]
            u.mem_write(producer,bytes(256))
            put(producer+20,1)
            for offset,value in ((112,color),(116,x),(120,y),(124,x+dx),(128,y+dy),(132,bits(alpha))):
                put(producer+offset,value)
            call(0x1015D0F0,ecx=producer)
            commands.append(f'C {color} {x} {y} {alpha} {x+dx} {y+dy}')
    snapshot = bytes(u.mem_read(pool+40,25620))
    drawing = True
    call(0x10157BB0,pool)
    drawing = False
    if limit == 160:
        assert len(records) == 640
    for row in records:
        assert row[36][0] == 3 and row[36][1] in (2,3)
        assert row['blend'] in (0,1)
        x, y = struct.unpack('<ii',word(row[28][0])+word(row[28][1]))
        values = (row['texture'],row['layer'],8*row['blend'],bits(1 if row[36][1]==2 else .5),
                  x,y,row[32][0],*row[88],row['alpha'])
        expected.append(' '.join(map(str,values)))
    commands.append('D')
    expected.append('end')


if __name__ == '__main__':
    initialize()
    for mode in (0,1):
        for n in (0,7,160):
            frame(mode,n)
    exe = ROOT / '.build' / ('rbnotegraphic.exe' if sys.platform=='win32' else 'rbnotegraphic')
    actual = subprocess.check_output([str(exe),'--effects'],input='\n'.join(commands)+'\n',text=True).splitlines()
    assert len(actual)==len(expected),(len(actual),len(expected))
    for index,(a,b) in enumerate(zip(actual,expected)):
        assert a==b,(index,a,b)
    print('PASS',len(expected)-6,'original note effects, layer order, transforms, blend and 128-entry limits')

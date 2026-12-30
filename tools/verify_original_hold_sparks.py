"""Compare the original 200-slot exit effect with the native stage implementation."""

import math
import random
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, chart, end, note, put, scratch, stack, u, word
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EIP,
                               UC_X86_REG_ESP, UC_X86_REG_FPCW)


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def update(address, owner):
    sp = stack+60000
    put(sp, end)
    u.reg_write(UC_X86_REG_ESP, sp)
    u.reg_write(UC_X86_REG_ECX, owner)
    u.emu_start(address, end, count=300000)
    assert u.reg_read(UC_X86_REG_EIP) == end


def sequences():
    # Zero random words put the first endpoint exactly 18 pixels to the
    # right. This tests the conversion sentinel for zero-length vectors.
    yield (0, 0, 0, 0), [[(384, 1098, 402, 1098, 25, 0)]]+[[]]*25
    rng = random.Random(2019121100)
    for n in range(6):
        words = [rng.getrandbits(32) for _ in range(4)]
        ticks = []
        for tick in range(128):
            requests = []
            for _ in range(rng.randrange(5)):
                requests.append((rng.randrange(768), rng.randrange(1360), rng.randrange(-50,850),
                                 rng.randrange(-50,1410), rng.randrange(-1,85), rng.randrange(2)))
            ticks.append(requests)
        yield words, ticks+[[]]*26
    yield (100, 244, 532, 88), [[(300, 770, 520, 250, 2 if i%2 else 25, i%2)
                                 for i in range(208)]]+[[]]+[[(300, 510, 460, 410, 9, 1)]*110]+[[]]*26


def main():
    stream = 0x10371FD0
    base, reserve, actors = scratch+0x1800, scratch+0x2000, scratch+0x4000
    sprite, table = scratch+0xd000, scratch+0xd100
    put(0x1247929C, base)
    put(base+36, reserve)
    put(note+160, chart)
    put(0x1250D708, 1)
    u.reg_write(UC_X86_REG_FPCW, 0x027F)
    put(sprite, table)
    for slot in (28, 36):
        put(table+slot, end+slot)
        u.mem_write(end+slot, b"\xc2\x08\x00")
    draws = []

    def receive(cpu, pc, size, context):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        if pc == 0x1002AC30:
            texture, x, y, alpha, layer, blend = struct.unpack("<IiiIII", cpu.mem_read(sp+4,24))
            assert (alpha, layer, blend) == (0x3E800000,63,1)
            name = bytes(cpu.mem_read(texture,32)).split(b"\0")[0]
            assert name in (b"eff_just_red_00", b"eff_just_blue_00")
            draws.append((x, y, int(name == b"eff_just_blue_00")))
            cpu.reg_write(UC_X86_REG_EAX, sprite)
            cpu.reg_write(UC_X86_REG_EIP, read(sp))
            cpu.reg_write(UC_X86_REG_ESP, sp+28)
        else:
            pair = struct.unpack("<ii",cpu.mem_read(sp+4,8))
            assert pair == ((3,3) if pc == end+36 else draws[-1][:2])

    for pc in (0x1002AC30, end+28, end+36):
        u.hook_add(UC_HOOK_CODE, receive, begin=pc, end=pc)
    commands, expected = [], []
    views = 0
    for words, ticks in sequences():
        u.mem_write(stream,struct.pack("<4I",*words))
        u.mem_write(actors,bytes(144*200))
        for i in range(200):
            put(reserve+28+4*i,actors+144*i)
            put(actors+144*i,0x1028DDBC)
        commands.append(" ".join(map(str,(len(ticks),*words))))
        for requests in ticks:
            commands.append(str(len(requests)))
            for request in requests:
                commands.append(" ".join(map(str,request)))
                for off, value in zip((100,104,316,320,300),request):
                    put(note+off,value)
                put(chart+280,request[-1])
                call(0x101589B0,esi=note)
            update(0x10006770, reserve)
            draws.clear()
            update(0x100067A0, reserve)
            row = list(struct.unpack("<4I",u.mem_read(stream,16)))
            data = u.mem_read(actors,144*200)
            visible = []
            for i in range(200):
                if not data[144*i+20]:
                    continue
                x, y = struct.unpack_from("<ii",data,144*i+100)
                fields = struct.unpack_from("<7I",data,144*i+112)
                blue = int(struct.unpack_from("<I",data,144*i+140)[0] == 0x10284990)
                row.extend([i, x, y, *fields, blue])
                visible.append((x,y,blue))
            assert draws == visible
            views += len(visible)
            expected.append(row)
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rbstagesession"+suffix)
    rows = subprocess.check_output([exe,"--hold-sparks"],input="\n".join(commands)+"\n",text=True).splitlines()
    assert len(rows) == len(expected)
    for tick,(raw,want) in enumerate(zip(rows,expected)):
        actual = list(map(int,raw.split()))
        assert len(actual) == len(want), (tick,len(actual),len(want))
        for j,(a,b) in enumerate(zip(actual,want)):
            if a == b:
                continue
            if j >= 4 and (j-4)%11 in (3,4,8,9):
                if all(math.isnan(struct.unpack("<f",word(v))[0]) for v in (a,b)):
                    continue
            raise AssertionError((tick,j,a,b,actual[:15],want[:15]))
    print(f"PASS {len(rows)} hold effect frames, {views} particle states and draws, shared RNG and exhaustion")


if __name__ == "__main__":
    main()

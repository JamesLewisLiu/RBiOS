"""Compare the scene 25 memory controls and offline session setup.

The original functions run against isolated guest memory with controlled
allocators, graphics, facility values and empty receive queues. No socket
or account operations are issued.
"""
import argparse
import bisect
import hashlib
from pathlib import Path
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_EDI as DI,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def session_trace(image):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    main, head, stack, end = 0x20000000, 0x20010000, 0x20030000, 0x20038000
    u.mem_map(main, 0x40000)

    def put(p, v):
        u.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    put(0x12477E84, main)
    put(0x10189724, end+16)
    put(0x10189528, end+32)
    u.reg_write(CW, 0x37F)

    def hook(cpu, address, size, unused):
        sp = cpu.reg_read(SP)
        ret, a, b, c, d = (word(sp+i*4) for i in range(5))
        pop = result = 0
        if address == end+16:
            cpu.mem_write(a, bytes([b & 255])*c)
            result = a
        elif address == end+32:
            key = bytes(cpu.mem_read(b, 32)).split(b"\0", 1)[0]
            if (a, key, d) == (9, b"portfw/globalip", 4):
                put(c, 0x630200C0)
            elif (a, key, d) == (6, b"portfw/globalport", 2):
                cpu.mem_write(c, struct.pack("<H", 4221))
            else:
                raise ValueError("Unexpected facility request")
        elif address == 0x1001B840:
            if a != head:
                raise ValueError("Non-empty session tree")
            pop = 4
        elif address == 0x1002F35D:
            if a != 20:
                raise ValueError("Unexpected receive allocation")
            result = head+64
        elif address == 0x10079D70:
            # The manager is external to the fields compared here.
            put(main+13276, 0)
        else:
            raise ValueError(hex(address))
        cpu.reg_write(AX, result)
        cpu.reg_write(SP, sp+4+pop)
        cpu.reg_write(IP, ret)

    for address in (end+16, end+32, 0x1001B840, 0x1002F35D, 0x10079D70):
        u.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)
    result = []
    for mode in range(3):
        for side in range(4):
            for seed in (1, 41, 713, 0xC013ACBD):
                u.mem_write(main, bytes(0x3440))
                put(main+12968, head)
                for field in (0, 4, 8):
                    put(head+field, head)
                put(main+13364, -1)
                put(0x1247C658, side)
                value = seed
                for i in range(4):
                    value = (1812433253*(value ^ (value >> 30))+i) & 0xFFFFFFFF
                    put(0x10371FD0+4*i, value)
                for iteration in range(2):
                    put(stack, end)
                    u.reg_write(SP, stack)
                    u.reg_write(DI, mode)
                    u.emu_start(0x1007DBC0, end, count=10000)
                    if u.reg_read(IP) != end or u.reg_read(SP) != stack+4:
                        raise ValueError(f"Incomplete session callback at {u.reg_read(IP):08x}")
                    row = [mode, side, seed, iteration]
                    row.extend(word(main+off) for off in (0, 4, 24, 32, 12904, 13280, 13284, 13300, 13304, 13364))
                    row.extend(word(0x10371FD0+4*i) for i in range(4))
                    result.append(" ".join(map(str, row)))
    return result


def memory_trace(image, sort, phase):
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    heap, stack, end = 0x20000000, 0x20700000, 0x207F0000
    u.mem_map(heap, 0x800000)
    blocks, movies = [], {}

    def put(p, value):
        u.mem_write(p, struct.pack("<I", value & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def string(p):
        return bytes(u.mem_read(p, 128)).split(b"\0", 1)[0]

    def alloc(size):
        nonlocal heap
        p = heap
        heap += (size + 15) & ~15
        if heap >= 0x20100000:
            raise RuntimeError("Memory window heap exceeded")
        blocks.append((p, size))
        return p

    def hook(u, address, size, _):
        sp, owner = u.reg_read(SP), u.reg_read(CX)
        ret, a, b, c, d = (word(sp + 4*i) for i in range(5))
        result = pop = 0
        if address == 0x10084D10:
            result = end+0xD000
        elif address == 0x100685C0:
            result, pop = a, 4
        elif address in (0x1002F218, 0x1002F35D, 0x10024520):
            result = alloc(a)
        elif address == 0x100290F0:
            if (a, b) not in ((32, 1024), (28, 1)):
                raise ValueError("Unexpected primitive")
            put(owner+4, 0x10000009 if a == 32 else 0x1000000A)
            put(owner+12, b)
            pop = 8
        elif address == 0x10066D20:
            table = alloc(4*c)
            put(a, table)
            put(a+4, c)
            for i in range(c):
                handle = end+0x1000+len(movies)*16
                put(handle, 0x1018A294)
                put(table+4*i, handle)
                movies[handle] = len(movies)+579+7*(sort != 0)
            result, pop = 1, 16
        elif address == 0x10033A90:
            u.mem_write(a, bytes([b & 255])*c)
            result = a
        elif address == end+16:
            src = string(b)
            if len(src) >= c:
                raise ValueError("Unexpected string length")
            u.mem_write(a, src+b"\0")
            result = a
        elif address in (0x10030866, 0x100307FE, 0x1002F9B6, 0x1002F823):
            src = string(c)
            if src == b"%s%02d" and address == 0x1002F9B6:
                src = string(word(d))+b"%02d" % word(d+4)
            elif src == b"%ss" and address == 0x1002F823:
                src = string(d)+b"s"
            if len(src) >= b or b > 256 or b"%" in src:
                raise ValueError("Unexpected format")
            u.mem_write(a, src+b"\0")
            result = len(src) if address in (0x1002F9B6, 0x1002F823) else 0
        elif address in (0x1002B0D0, 0x10029810, 0x10029920, 0x1002B580):
            pop = 4
        elif address in (0x100297E0, 0x100297F0):
            pop = 12
        else:
            raise ValueError(hex(address))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    put(0x10189720, end+16)
    u.reg_write(CW, 0x37F)
    for addr in (0x10084D10, 0x100685C0, 0x1002F218, 0x1002F35D, 0x10024520, 0x100290F0,
                 0x10066D20, 0x10033A90, end+16, 0x10030866, 0x100307FE, 0x1002F9B6,
                 0x1002F823, 0x1002B0D0, 0x10029810, 0x10029920, 0x1002B580,
                 0x100297E0, 0x100297F0):
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def run(pc, owner=0, *args):
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(AX, owner)
        u.reg_write(SI, owner)
        u.reg_write(CX, owner)
        for index, arg in enumerate(args):
            put(stack+4+index*4, arg)
        u.emu_start(pc, end, count=500000)
        if u.reg_read(IP) != end or u.reg_read(SP) != stack+4+4*len(args):
            raise RuntimeError("Constructor failed")

    scene = alloc(544)
    run(0x100E3220, 0, scene)
    table = alloc(40)
    put(scene+72, table)
    put(scene+76, 10)
    put(scene+516, sort)
    for i in range(10):
        ptr = end+0x1000+16*i
        put(table+4*i, ptr)
        put(ptr, 0x1018A294)
        movies[ptr] = i+1
    run(0x10184FB0)
    option = alloc(92)
    run(0x1011C560, option)
    put(scene+220, option)
    plate = alloc(72)
    run(0x1012D6A0, 0, plate)
    put(scene+292, plate)
    ghost = alloc(132)
    run(0x10106760, 0, ghost)
    put(scene+296, ghost)
    put(0x10A71070, 0x20100000)
    u.mem_write(0x202EBE18, bytes([255])*(144*945))
    put(0x10A71058, 0x20500000)
    put(0x205029C0, int(sort == 1))
    put(0x10A71054, end+0xB000)
    put(end+0xB000+20, phase)
    put(end+0xD000+240, 1)
    put(end+0xD000+244, 5)
    put(end+0xD000+248, 2)
    if phase:
        u.mem_write(scene+515, bytes([1]))
    put(stack+0x18, word(table))
    put(stack+0x1C, scene+72)
    put(stack+0x20, scene+156)
    u.reg_write(SP, stack)
    u.reg_write(DI, scene)
    u.reg_write(SI, 0)
    u.emu_start(0x100E790F, 0x100E7F42, count=200000)
    if u.reg_read(IP) != 0x100E7F42:
        raise RuntimeError(f"Binding failed at {u.reg_read(IP):08x}")

    # Skip prior owners. Normalize the enclosing sentinel and all internal
    # pointers to the same one-based references used by the native test.
    live = blocks[6:]
    starts = [base for base, _ in live]
    def normalized(address, length):
        data = u.mem_read(address, length)
        for j in range(0, length-3, 4):
            v = struct.unpack_from("<I", data, j)[0]
            if v in movies:
                token = movies[v]
            elif starts[0] <= v < heap:
                index = bisect.bisect_right(starts, v)-1
                delta = v-starts[index]
                if delta >= live[index][1]:
                    raise ValueError("Bad memory reference")
                token = ((index+1)<<16) | delta
            elif v == blocks[2][0]:
                token = 0
            else:
                continue
            struct.pack_into("<I", data, j, token)
        return f"{length} {hashlib.md5(data).hexdigest()}"
    return [normalized(scene+252,40),normalized(scene+304,109)]+[normalized(a,n) for a,n in live]


def choice_trace(image):
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    music, records, scene, stack, end = 0x20000000, 0x20300000, 0x20400000, 0x204F0000, 0x204FF000
    cpu.mem_map(music, 0x500000)
    common, cabinet = scene+0x8000, scene+0x9000

    def put(p, value):
        cpu.mem_write(p, struct.pack("<I", value))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    for addr, value in ((0x10A71070, music), (0x10A71074, records), (0x10A71050, common),
                        (0x10A71078, cabinet), (0x10A71058, scene+0x1000), (cabinet+4, 1)):
        put(addr, value)
    cpu.mem_write(music+0x1EBE18, bytes([255])*(144*945))
    for song in range(945):
        put(music+0x1EBE30+144*song, 5)
    put(music+0x1EBE30+144*44, 1)
    put(music+0x1EBE34+144*44+8, 2)
    outputs = []

    def capture(u, address, size, _):
        sp = u.reg_read(SP)
        choice = word(sp+4), word(sp+8)
        if choice != (word(scene+416), word(scene+420)) or choice != (word(0x1247C588), word(0x1247C58C)):
            raise ValueError("Selected chart does not match friend dispatch")
        outputs.append((*choice, word(records+0x40BC)))
        u.reg_write(SP, sp+12)
        u.reg_write(IP, word(sp))

    cpu.hook_add(UC_HOOK_CODE, capture, begin=0x10113330, end=0x10113330)
    for song, diff, default, second, last in (
        (44, 2, 44, 0, 0), (44, 0, 44, 0, 0), (946, 3, 44, 0, 0),
        (946, 0, 946, 1, 0), (946, 4, 946, 0, 0), (111, 0, 946, 0, 2),
    ):
        put(0x1247C588, song)
        put(0x1247C58C, diff)
        put(common+8, default)
        put(records+0x90+148*(44+945*2), 2)
        put(records+0x90+148*852, second)
        put(records+0x40BC, last)
        put(stack, end)
        put(stack+4, scene)
        cpu.reg_write(SP, stack)
        cpu.emu_start(0x100E3CD0, end, count=30000)
        if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+8:
            raise ValueError(f"Selection stopped at {cpu.reg_read(IP):08x}")
    return [" ".join(map(str, row)) for row in outputs]


def poll_trace(image, mode, cancel, grade, option):
    """Run 100E3540 with a closed service and no connected peer."""
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    scene = 0x20000000
    u.mem_map(scene, 0x40000)
    net, account, profile, vector, service, stack, end = (
        scene+i*4096 for i in (1, 6, 7, 9, 10, 50, 55)
    )

    def put(p, value):
        u.mem_write(p, struct.pack("<I", value))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    # A single service in the native vector. Intercept only its admission
    # method, the empty peer lookup and memory fills. No socket is created.
    for p, value in (
        (0x12477E84, net), (0x10A7105C, account), (0x10A71068, profile),
        (0x10189724, end+4), (net, mode), (0x1249B6C4, vector-520),
        (vector, vector+24), (vector+24, vector), (vector+12, vector+28),
        (vector+16, vector+32), (vector+28, service), (service, service+16),
        (service+48, end+8), (profile+24, grade), (account+23, option),
    ):
        put(p, value)
    for i in (0, 4, 27):
        put(profile+312+128*i, 1)
        put(profile+396+128*i, int(i != 4))
    u.mem_write(net+12864, b"\x01\x01")
    matching = scene+0xB000
    put(scene+240, matching)
    put(scene+460, 1)
    put(0x101896F8, end+12)
    u.mem_write(0x1247C698, b"\x55"*0x6F14)
    attempts = friends = 0

    def hook(cpu, pc, size, unused):
        nonlocal attempts, friends
        sp = cpu.reg_read(SP)
        ret, a, b, c = (word(sp+4*i) for i in range(4))
        if pc in (0x10033A90, end+4):
            if c not in (6, 0x200, 0x3200, 0x320C, 0x3B10):
                raise ValueError(f"Unexpected music poll fill {c}")
            cpu.mem_write(a, bytes([b])*c)
            cpu.reg_write(AX, a)
        elif pc == end+8:
            attempts += 1
            cpu.reg_write(AX, 0)
        elif pc == end+12:
            if a != 0x124C8550 or b != net+52 or c:
                raise ValueError("Expected an empty offline music publication")
            cpu.reg_write(AX, a)
        elif pc == 0x1009ABD0:
            friends = word(sp+16)
            return
        elif pc == 0x10059640:
            if a:
                raise ValueError("Unexpected peer handle")
            cpu.reg_write(AX, 0)
        cpu.reg_write(SP, sp+4)
        cpu.reg_write(IP, ret)

    for pc in (0x10033A90, end+4, end+8, end+12, 0x10059640, 0x1009ABD0):
        u.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    rows = []
    for frame in range(740):
        if frame == cancel:
            u.mem_write(scene+505, b"\x01")
        put(stack, end)
        u.reg_write(SP, stack)
        u.reg_write(SI, scene)
        u.emu_start(0x100E3540, end, count=12000)
        if u.reg_read(IP) != end or u.reg_read(SP) != stack+4:
            raise ValueError(f"Music poll stopped at {u.reg_read(IP):08x}")
        if not frame and (word(scene+460) or word(matching+120) != 0x1247C698 or
                          any(u.mem_read(0x1247C698, 0x6F14))):
            raise ValueError("Missing initial music list refresh")
        row = [word(scene+504)&255, word(net+4), word(net+24), word(net+32), word(net+13368)&255,
               word(0x1249842C), word(0x12498430), attempts, word(0x12498428)&255,
               word(0x12498429)&255, friends]
        rows.append(" ".join(map(str, row)))
    return rows


def selection_trace(image, case):
    """Exercise 100E8050 after the separately tested folder and choice calls."""
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x10000000, 0x3000000)
    cpu.mem_write(0x10000000, image)
    scene = 0x20000000
    cpu.mem_map(scene, 0x200000)
    info, catalog, folder, bar, jump = (scene+i*4096 for i in (1, 2, 128, 4, 5))
    table, head, render, menu, frames = (scene+i*4096 for i in (6, 7, 8, 9, 10))
    stack, end = scene+0x1F0000, scene+0x1FF000
    song = 0x101B4198+42*556
    parts = [scene+0x10000+256*i for i in range(15)]
    numbers = [scene+0x20000+256*i for i in range(4)]
    controls = [scene+0x30000+256*i for i in range(4)]
    rows = []

    def put(p, v):
        cpu.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(cpu.mem_read(p, 4), "little")

    def key(p):
        return bytes(cpu.mem_read(p, 64)).split(b"\0", 1)[0]

    def emit(p, n):
        rows.append(f"{n} {hashlib.md5(cpu.mem_read(p, n)).hexdigest()}")

    for offset, value in ((72, frames), (80, scene), (88, 0x100E71B0), (184, catalog),
                          (188, info), (204, jump), (216, bar), (272, parts[0]), (416, 42), (420, 1)):
        put(scene+offset, value)
    cpu.mem_write(scene+129, b"\x01")
    put(frames, 1)
    put(0x10A57DD8, render)
    put(0x10A57F58, menu)
    put(menu+96, menu+256)
    put(menu+256+28, end+4)
    put(0x1247C5F0, 6)
    put(0x1247C5F4, 36 if case == 13 else 14)
    put(catalog+4, folder)
    put(folder, 0x1028F640)
    put(folder+7684, 1)
    put(folder+629728, 328)
    put(folder+629748, 0x3F800000)
    put(folder+8380, 2)
    cpu.mem_write(folder+9071, b"\x11")
    put(0x124A3EFC, head)
    put(head, head)
    put(head+4, head)
    put(info+16, 54)
    put(info+60, table)
    put(info+64, 9)
    put(info+100, table+128)
    for i in range(9):
        movie = table+256+i*64
        put(table+4*i, movie)
        put(movie, 0x1018A294)
    for i, part in enumerate(parts):
        if i:
            put(info+100+i*4, part)
        put(part, 0x10293C64)
        cpu.mem_write(part+12, b"\x01")
    for i in range(4):
        put(info+196+4*i, numbers[i])
        put(info+84+4*i, controls[i])
        put(controls[i]+28, word(table+20+4*i))
        for offset, v in ((4, -1), (8, -1), (12, 1), (16, 1)):
            put(numbers[i]+offset, v)
        put(0x102427C0+42*16+4*i, (7, 42, 0, 0)[i])
    # Controlled tempo and jacket values live only in the emulated test map.
    cpu.mem_write(song+456, struct.pack("<hh", 95, 194 if case else 95))
    cpu.mem_write(song+352, b"sample\0")

    def hook(u, address, size, unused):
        sp = u.reg_read(SP)
        ret, a, b, c, d = (word(sp+4*i) for i in range(5))
        pop = result = 0
        if address in (0x100E7380, 0x100E3CD0, end+4, 0x1002D990, 0x1002B0D0,
                       0x100297B0, 0x10029920, 0x10029CB0):
            pop = 4
        elif address in (0x10029800, 0x10029840, 0x10128EA0):
            pop = 8
        elif address == 0x1008E130:
            result = u.reg_read(SI)+320+32*u.reg_read(AX)
        elif address == 0x10020D50:
            result = head+16
        elif address == 0x10030866:
            u.mem_write(a, key(c)+b"\0")
        elif address == 0x1002F9B6:
            u.mem_write(a, key(c) % word(d)+b"\0")
        elif address == 0x101228F4:
            # Provide the two eligible charts before 10121030 initializes the controls.
            u.mem_write(info+212, b"\x01\x01\0\0")
            u.reg_write(IP, 0x10122ABD)
            return
        elif address == 0x10096490:
            if a != 7 or struct.unpack("<d", u.mem_read(sp+8, 8))[0] != 140:
                raise ValueError("Unexpected display timing")
        elif address not in (0x100E3160, 0x100238F0, 0x10023770, 0x10096190, 0x100E2870):
            raise ValueError(hex(address))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    for pc in (0x100E7380, 0x100E3CD0, 0x100E3160, 0x1008E130, 0x10020D50, 0x100238F0,
               0x10023770, 0x10030866, 0x1002F9B6, 0x10128EA0, 0x101228F4, 0x10029800,
               0x100297B0, 0x10029920, 0x10029CB0, 0x10029840, 0x1002D990, 0x1002B0D0,
               0x10096490, 0x10096190, 0x100E2870, end+4):
        cpu.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
    cpu.reg_write(CW, 0x37F)
    for pc in (0x100E8050, 0x1000DEC0):
        put(stack, end)
        cpu.reg_write(SP, stack)
        cpu.reg_write(CX, scene)
        cpu.reg_write(SI, scene+80)
        try:
            cpu.emu_start(pc, end, count=20000)
        except Exception as exc:
            raise ValueError(f"Selection fault at {cpu.reg_read(IP):08x}") from exc
        if cpu.reg_read(IP) != end or cpu.reg_read(SP) != stack+4:
            raise ValueError(f"Selection stopped at {cpu.reg_read(IP):08x}")
    for part in parts:
        rows.append(f"{word(part+12)&255} {key(part+56).decode()}")
    bpm = (word(table+128+28)-table-256)//64+493
    rows.append(f"{word(info+20)} {word(info+24)} {bpm} {word(parts[1]+212)}")
    for control, number in zip(controls, numbers):
        rows.append(" ".join(map(str, [word(control+12)&255]+[word(number+j) for j in (4, 8, 12, 16)])))
    rows.append(f"{word(jump+36)} {word(jump+44)} {word(jump+48)&255} {word(jump+160)} {word(jump+164)}")
    emit(jump+168, 692)
    emit(scene+120, 20)
    emit(render+744, 16)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("processes", type=Path)
    parser.add_argument("network", type=Path)
    parser.add_argument("data", type=Path, nargs="?")
    args = parser.parse_args()
    if args.data is None:
        args.data = args.processes.with_name("rboriginalgamedata"+args.processes.suffix)
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    for name, executable in (("music-session", args.network), ("music-memory", args.processes),
                             ("music-choice", args.data), ("music-selection", args.processes),
                             ("music-polls", args.network)):
        if name == "music-session":
            expected = session_trace(image)
            arguments = []
        elif name == "music-polls":
            expected = []
            for case in ((0, 740, 0, 0), (0, 23, 55, 1), (1, 740, 48, 0), (2, 740, 61, 1)):
                expected.extend(poll_trace(image, *case))
            arguments = []
        elif name == "music-selection":
            expected = []
            for case in (0, 1, 13):
                expected.extend(selection_trace(image, case))
            arguments = []
        elif name == "music-choice":
            expected = choice_trace(image)
            arguments = [str(args.module)]
        else:
            expected = []
            for sort, phase in ((0, 0), (1, 22), (2, 19)):
                expected.extend(memory_trace(image, sort, phase))
            arguments = [str(args.module)]
        actual = subprocess.check_output(
            [str(executable.resolve()), "--"+name, *arguments], text=True
        ).splitlines()
        if len(actual) != len(expected):
            raise ValueError((name, len(actual), len(expected)))
        for i, (left, right) in enumerate(zip(actual, expected)):
            if left != right:
                raise ValueError(f"{name} row {i}: native {left} vs original {right}")
        print("PASS", name, len(actual), "records")


if __name__ == "__main__":
    main()

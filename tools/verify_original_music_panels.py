"""Compare the selection pool, information, detail and friend allocation graphs.

The pinned module runs only in isolated memory. The fixture supplies allocation,
AFP movie handles, text metrics and a bounded set of string helpers.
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
    UC_X86_REG_EDX as DX,
    UC_X86_REG_ESI as SI,
    UC_X86_REG_ECX as CX,
    UC_X86_REG_ESP as SP,
    UC_X86_REG_EIP as IP,
    UC_X86_REG_FPCW as CW,
)
from verify_original_guest import DIGEST


def trace(image, information=False, recommendations=None):
    windows = recommendations is not None
    first_movie = 527 if windows else 493 if information else 12
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    u.mem_map(0, 4096)
    u.mem_map(0x10000000, 0x3000000)
    u.mem_write(0x10000000, image)
    heap, stack, end = 0x20000000, 0x20700000, 0x207F0000
    u.mem_map(heap, 0x800000)
    overrides, clips, retired = [], [], set()
    blocks, movies, descriptions = [], {}, []

    def put(p, v):
        u.mem_write(p, struct.pack("<I", v & 0xFFFFFFFF))

    def word(p):
        return int.from_bytes(u.mem_read(p, 4), "little")

    def string(p):
        return bytes(u.mem_read(p, 128)).split(b"\0", 1)[0]

    def alloc(size):
        nonlocal heap
        p = heap
        heap += (size + 15) & ~15
        if heap >= stack - 0x10000:
            raise RuntimeError("Fixture heap exceeded")
        blocks.append((p, size))
        return p

    for i, field in enumerate((0x10189720, 0x10189714, 0x101891EC)):
        put(field, end + 16 + 4*i)
    put(0x10189708, end+28)
    put(0x10189730, end+32)
    put(0x10A710C8, end+0xC000)
    put(0x10A71068, end+0x9000)
    put(0x10A7106C, end+0xA000)
    put(0x124A3EE8, end + 0x200)
    put(end + 0x200, 0x124A3EE8)
    put(0x124A3EFC, end + 0x100)
    put(end + 0x100, end + 0x100)
    put(end + 0x104, end + 0x100)
    u.mem_write(end + 64, b"\xD9\xE8\xC2\x08\x00")  # fld1, ret 8
    u.reg_write(CW, 0x37F)

    def movie(destination, descriptor):
        handle = end + 0x1000 + len(movies)*16
        put(handle, 0x1018A294)
        put(destination, handle)
        movies[handle] = len(movies)+first_movie
        descriptions.append(descriptor)
        return 1

    def hook(u, address, size, _):
        sp = u.reg_read(SP)
        owner = u.reg_read(CX)
        ret, a, b, c, d = (word(sp + 4*i) for i in range(5))
        result = pop = 0
        if address in (0x100A28C0, 0x1002A810, 0x1002A910):
            result = 1
            pop = 4 if address == 0x1002A910 else 0
        elif address == 0x10066C30:
            result = movie(u.reg_read(SI), (42, string(u.reg_read(AX)).decode(), a, 1, 0))
        elif address == 0x10024520:
            result = alloc(a)
        elif address == 0x100290F0:
            if (a, b) != (41, 1):
                raise ValueError("Unexpected sort primitive")
            put(owner+4, 0x10000008)
            pop = 8
        elif address == 0x10067090:
            row = u.reg_read(AX)
            result = movie(a, (word(row), string(word(row+4)).decode(), word(row+8),
                               word(row+12), word(row+16)&255))
        elif address == 0x1002B330:
            clips.append((a, b, c, d))
            pop = 16
        elif address == 0x1002B3F0:
            pop = 16
        elif address in (0x10029810, 0x1002D8C0):
            pop = 4
        elif address in (0x1002B660, 0x1002B620, 0x10029960):
            x, y = (160, 418) if address == 0x10029960 else (0, 0)
            put(a, x)
            put(b, y)
            pop = 8
        elif address == 0x100755F0:
            # The controlled rows have empty names. Check the request,
            # leaving formatted string output to the mounted host test.
            if not string(b).endswith(b"%s") or string(c):
                raise ValueError("Unexpected recommendation label")
        elif address == 0x1002F337:
            if a:
                retired.add(a)
        elif address in (0x1002F218, 0x1002F35D):
            result = alloc(a)
        elif address == 0x10066D20:
            table = alloc(4*c)
            put(a, table)
            put(a+4, c)
            for i in range(c):
                row = b + i*20
                key = string(word(row+4)).decode("ascii")
                movie(table+4*i, (word(row), key, d+word(row+8), word(row+12), word(row+16)&255))
            result, pop = 1, 16
        elif address == 0x10033A90:
            u.mem_write(a, bytes([b & 255])*c)
            result = a
        elif address in (end + 16, end + 20):
            src = string(b)
            if len(src) >= c:
                raise ValueError("Unexpected string length")
            u.mem_write(a, src+b"\0")
            result = a
        elif address == end + 24:
            if word(sp+20):
                u.mem_write(word(sp+20), b" \0\0\0")
            result, pop = 2, 24
        elif address in (0x10030866, 0x100307FE, 0x1002F9B6):
            src = string(c)
            if len(src) >= b or b > 128 or b"%" in src:
                raise ValueError("Unexpected format")
            u.mem_write(a, src+b"\0")
            result = len(src) if address == 0x1002F9B6 else 0
        elif address == 0x100316CB:
            if word(c) != 0:
                raise ValueError("Unexpected wide format")
            put(a, 0)
        elif address == 0x1002F427:
            if a:
                raise ValueError("Unexpected deallocation")
        elif address == 0x10075D70:
            if a != (14 if information or windows else 13):
                raise ValueError(f"Unexpected caption style {a}")
            u.reg_write(IP, end + 64)
            return
        elif address == 0x1002B0D0:
            put(owner+4, a)
            pop = 4
        elif address == 0x1002B640:
            result = word(owner+4)
        elif address == 0x1002B250:
            pop = 8
        elif address == 0x1002B580:
            pop = 4
        elif address == end + 28:
            u.reg_write(DX, 0)
            result = 41000
        elif address == end + 32:
            fmt = string(c)
            if b not in (16, 32) or fmt.count(b"%02d") != 1:
                raise ValueError(f"Bad friend format {fmt}")
            output = fmt % d
            u.mem_write(a, output+b"\0")
            result = len(output)
        elif address == 0x10029CB0:
            pop = 4
        elif address == 0x1002A260:
            put(a,190)
            put(b,310)
            pop = 8
        elif address == 0x1002F823:
            fmt = string(c)
            if fmt.count(b"%02d") != 1 or d > 9 or b != 64:
                raise ValueError(f"Unexpected numeric format {fmt} {d}")
            text = fmt % d
            u.mem_write(a, text+b"\0")
            result = len(text)
        elif address == 0x10029840:
            overrides.append((movies[owner], string(a).decode(), string(b).decode()))
            pop = 8
        elif address == 0x100297E0:
            pop = 12
        elif address == 0x10029920:
            if string(a) in (b"friend_card", b"card_00", b"card_01", b"card_03",
                             b"position_range_l", b"position_range_r"):
                result = a
            pop = 4
        elif address == 0x10029E70:
            if string(owner) != b"card_00":
                raise ValueError("Unexpected origin")
            put(a, 166)
            put(b, 864)
            pop = 8
        elif address in (0x10029EE0, 0x10029F20, 0x1002A030, 0x1002A070):
            if windows:
                marker, result = {
                    0x10029EE0: (string(owner), 19 if string(owner).endswith(b"l") else 749),
                    0x10029F20: (b"position_range_l", 774),
                }[address]
            elif information:
                marker = b"friend_card"
                result = {0x10029EE0:384, 0x10029F20:212, 0x1002A030:95, 0x1002A070:155}[address]
            else:
                marker, result = {
                    0x10029EE0: (b"card_03", 494), 0x10029F20: (b"card_01", 1018),
                    0x1002A030: (b"card_00", 170), 0x1002A070: (b"card_00", 90)
                }[address]
            if string(owner) != marker:
                raise ValueError("Unexpected grid anchor")
        else:
            raise ValueError(hex(address))
        u.reg_write(AX, result)
        u.reg_write(SP, sp+4+pop)
        u.reg_write(IP, ret)

    if windows:
        for addr in (0x100A28C0, 0x1002A810, 0x1002A910, 0x10066C30, 0x10024520, 0x100290F0,
                     0x10067090, 0x1002B330, 0x1002B3F0, 0x10029810, 0x1002D8C0, 0x1002B660,
                     0x1002B620, 0x10029960, 0x100755F0, 0x1002F337):
            u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)
    for addr in (0x1002F218, 0x1002F35D, 0x10066D20, 0x10033A90, end + 16,
                 end + 20, end + 24, 0x10030866, 0x100307FE, 0x1002F9B6,
                 0x100316CB, 0x1002F427, 0x10075D70, 0x1002B0D0, 0x1002B640, 0x1002B250, 0x1002B580,
                 0x1002F823, 0x10029840, 0x100297E0, 0x10029920, 0x10029E70, 0x10029EE0, 0x10029F20,
                 0x1002A030, 0x1002A070, end+28, end+32, 0x10029CB0, 0x1002A260):
        u.hook_add(UC_HOOK_CODE, hook, begin=addr, end=addr)

    def run(pc, owner=0, *args):
        put(stack, end)
        u.reg_write(SP, stack)
        eax = owner if pc in (0x10123A30, 0x10119FE0, 0x1010D410) else 42
        u.reg_write(AX, 0 if pc == 0x10112ED0 else eax)
        u.reg_write(SI, owner)
        u.reg_write(CX, owner)
        for index, arg in enumerate(args):
            put(stack+4+index*4,arg)
        try:
            u.emu_start(pc, end, count=5000000)
        except Exception as exc:
            sp = u.reg_read(SP)
            raise RuntimeError(f"Original call stopped at {u.reg_read(IP):08x}, stack {sp:08x}") from exc
        if u.reg_read(IP) != end or u.reg_read(SP) != stack+4+4*len(args):
            raise RuntimeError("Panel procedure did not return cleanly")

    run(0x101880E0)
    run(0x10184510)
    run(0x10184230)
    run(0x10184260)
    friends = folder = recommendation = None
    if windows:
        recommendation = alloc(284)
        run(0x10111690, 0, recommendation)
        run(0x10184540)
        run(0x101845A0)
        if recommendations:
            # Two sparse in-memory recommendation banks, with one existing friend.
            for j in (0, 1, 2, 3, 4, 5, 7):
                row = end+0xC004+36*j
                put(row, 11+j)
                put(row+24, j+1)
                put(row+28, [0, 9, 120, 1450, 10928, 0, 0, 9764][j])
                put(row+32, j-1)
            put(end+0x9000+312, 12)
        run(0x10111800, recommendation, 29)
        music = end+0x580
        put(music, 0x1018A294)
        jump = alloc(0x360)
        run(0x1010FE90, jump)
        run(0x101101A0, jump, music, 47)
        sort = alloc(224)
        run(0x1010F450, sort)
        run(0x1010F500, sort, music, 39)
        genre = alloc(80)
        run(0x10123A30, genre)
        run(0x10123B60, genre, 29)
        shop = alloc(100)
        run(0x10119FE0, shop)
        run(0x1011A060, shop, 29)
        rival = alloc(120)
        run(0x1010D410, rival)
        run(0x1010D690, rival, 25, 57)
        bar = alloc(244)
        run(0x1011CF30, bar)
        run(0x1011CD20, bar, music, 53)
        movies[music] = 1
        blocks = [block for block in blocks if block[0] not in retired]
        if len(blocks) != (204 if recommendations else 181):
            raise ValueError("Unexpected recommendation allocation count")
        if len(clips) < 10 or any(clip != (48, 456, 672, 418) for clip in clips):
            raise ValueError("Incorrect clipping rectangle")
    elif information:
        main = end+0x500
        put(main, 0x1018a294)
        owner = alloc(0x110)
        run(0x101217D0,0,owner)
        run(0x10121930,owner,main,54,42)
        detail = alloc(0x6c)
        run(0x10122C30,0,detail)
        run(0x10122F60,detail,44)
        friends = alloc(92)
        run(0x101132A0,0,friends)
        music = end+0x580
        put(music,0x1018A294)
        run(0x10113670,friends,music,70)
        run(0x10112ED0,friends)
        movies[music] = 1
        movies[main] = 3
        if len(blocks) != 347 or len(descriptions) != 34:
            raise ValueError("Unexpected music controls graph")
        expected = [(496, "main_decide_bt_text", "main_decide_bt_text_00")]
        for i, suffix in enumerate(("b", "m", "h", "wh")):
            for key in ("main_dif_title", "main_dif_base"):
                expected.append((498+i, key, key+"_"+suffix))
        for i in range(8):
            expected.append((503+3*i, "friend_card_rank_as", f"friend_card_rank_as_{i:02d}"))
            expected.append((503+3*i, "friend_card_waku", f"friend_card_waku_{min(i,3):02d}"))
        if overrides != expected or any(desc[0] != 42 for desc in descriptions):
            raise ValueError("Unexpected music control textures")
        # The guest name is a reference to the fallback string in the PE.
        # The native program uses an index into the session's string owner.
        if word(blocks[105][0]+4) != 0x10240704:
            raise ValueError("Expected the empty-name fixture")
        put(blocks[105][0]+4, 1)
    else:
        run(0x10125EF0)
        before = (len(blocks), len(movies))
        run(0x10125EF0)
        if before != (len(blocks), len(movies)):
            raise ValueError("Pool was rebuilt on re-entry")
        folder = alloc(0x99C24)
        run(0x10125CC0, 0, folder)
        run(0x10125BB0, folder, 7, 57)
        run(0x10125A60, folder)
        if len(blocks) != 1983 or len(movies) != 481:
            raise ValueError("Unexpected view pool or folder size")
        if descriptions[:480] != descriptions[:8]*60 or descriptions[-1] != (42, "card_all", 89, 1, 0):
            raise ValueError("Unexpected movie descriptors")
        if word(0x1036C994) != blocks[0][0]+4 or word(0x1036C998) or word(0x1036C99C) != 60:
            raise ValueError("Unexpected free list")
        if word(0x124A3F00) != 60 or word(0x12476A40) != 1:
            raise ValueError("Unexpected jacket list or owner count")
    descriptors = 6 if windows else 10 if information else 8
    result = [" ".join(map(str, row)) for row in descriptions[:descriptors]]
    starts = [addr for addr, _ in blocks]
    for addr, length in blocks:
        data = u.mem_read(addr, length)
        for offset in range(0, length-3, 4):
            value = struct.unpack_from("<I", data, offset)[0]
            if value in movies:
                token = movies[value]
            elif windows and end+0xC004 <= value < end+0xC000+364:
                token = value-(end+0xC000)
            elif value == end+0x100:
                token = 0xFFFF0000
            elif starts[0] <= value < heap:
                index = bisect.bisect_right(starts, value)-1
                if addr == friends and offset in (76, 80):
                    # One-past-the-end of the single guest row coincides
                    # with the allocation immediately following the vector.
                    index = 105
                if addr == recommendation and offset in (252, 256, 276, 280):
                    index = starts.index(word(recommendation+(248 if offset <= 256 else 272)))
                delta = value-starts[index]
                if delta > blocks[index][1] or (delta == blocks[index][1] and not information and not windows):
                    raise ValueError("Unexpected guest pointer")
                if addr == folder and 477792 <= offset < 492912:
                    if starts[index] != folder:
                        raise ValueError("Nonlocal folder record")
                    token = delta
                else:
                    if delta > 65535:
                        raise ValueError("Unrepresentable offset")
                    token = ((index+1)<<16) | delta
            else:
                continue
            struct.pack_into("<I", data, offset, token)
        result.append(f"{length} {hashlib.md5(data).hexdigest()}")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    raw = args.module.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Unexpected game module")
    image = pefile.PE(data=raw, fast_load=True).get_memory_mapped_image()
    for option in ("--music-panels", "--music-info", "--music-windows"):
        if option == "--music-windows":
            expected = trace(image, recommendations=False) + trace(image, recommendations=True)
        else:
            expected = trace(image, option == "--music-info")
        actual = subprocess.check_output(
            [str(args.executable.resolve()), option], text=True
        ).splitlines()
        if len(expected) != len(actual):
            raise ValueError((option, len(expected), len(actual)))
        for i, (left, right) in enumerate(zip(expected, actual)):
            if left != right:
                raise ValueError(f"{option} row {i}: original {left}, native {right}")
    print("PASS 60 music views, 481 movies, 3780 folder records and 1983 normalized blocks")
    print("PASS music information, score detail and eight friend cards, 347 normalized blocks")
    print("PASS empty and populated recommendation, sort, genre, shop, rival and scroll bindings, 385 live blocks")


if __name__ == "__main__":
    main()

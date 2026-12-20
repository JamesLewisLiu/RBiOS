"""Compare the four original BM2D/AFP startup images in test-only memory. No Windows loader or file writes."""

from pathlib import Path
import sys, struct, hashlib, collections, io, argparse, subprocess, json

hashes = {
    'reflecbeat.dll': 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8',
    'libavs-win32.dll': 'd062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91',
    'libafp-win32.dll': '9542ded21dd85474b8323a36ff019bc5dbae8717d903295c32e36a52b0c93d08',
    'libafputils-win32.dll': '2fbf7ef5c8512dd17edaa12713a70bc91488816ba35907a1a5576b04d28fd05c',
}


def paired(args, native, writes):
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_ECX as ECX,
        UC_X86_REG_EDX as EDX,
        UC_X86_REG_EIP as EIP,
        UC_X86_REG_ESP as ESP,
        UC_X86_REG_EAX as EAX,
    )
    import pefile

    u = Uc(UC_ARCH_X86, UC_MODE_32)
    game = 0x10000000
    avs = 0x18000000
    afp = 0x20000000
    afpu = 0x24000000
    mem = 0x30000000
    util = 0x32000000
    end = 0x600F0000
    stack = 0x600E0000
    device = 0x60001000
    exports = {}
    imports = []
    for name, base in zip(hashes, (game, avs, afp, afpu), strict=True):
        path = args.game_root / 'modules' / name
        blob = path.read_bytes()
        assert hashlib.sha256(blob).hexdigest() == hashes[name]
        pe = pefile.PE(data=blob)
        old = pe.OPTIONAL_HEADER.ImageBase
        for group in pe.DIRECTORY_ENTRY_IMPORT:
            for sym in group.imports:
                imports.append(
                    (
                        sym.address - old + base,
                        group.dll.decode().lower(),
                        sym.name if sym.name else sym.ordinal,
                    )
                )
        if hasattr(pe, 'DIRECTORY_ENTRY_EXPORT'):
            for sym in pe.DIRECTORY_ENTRY_EXPORT.symbols:
                for k in [sym.name, sym.ordinal]:
                    exports[(path.name, k)] = base + sym.address
        im = pe.get_memory_mapped_image(ImageBase=base)
        u.mem_map(base, (len(im) + 4095) & ~4095)
        u.mem_write(base, im)
    for addr, lib, name in imports:
        if (lib, name) in exports:
            u.mem_write(addr, struct.pack('<I', exports[lib, name]))
    u.mem_map(0, 4096)
    u.mem_map(0x60000000, 0x100000)
    u.mem_map(mem, 0x1400000)
    u.mem_map(util, 0x4800000)

    def get(p):
        return struct.unpack('<I', u.mem_read(p, 4))[0]

    def put(p, n):
        u.mem_write(p, struct.pack('<I', n & 0xFFFFFFFF))

    def words(p, n):
        return list(struct.unpack('<' + 'I' * n, u.mem_read(p, 4 * n)))

    def x(k):
        return exports['libavs-win32.dll', k]

    put(0x10A57F48, device)
    put(device, device + 0x100)
    put(device + 0x100 + 192, end + 16)
    ops = {
        0x1002F35D: 'new',
        0x1003404C: 'aligned',
        x(15): 'mutex',
        x(232): 'set',
        0x10033A90: 'set',
        afp + 0x1F010: 'version',
        end + 16: 'viewport',
        0x1016A33E: 'stop',
        0x1003005B: 'atexit',
        0x1002F6DC: 'malloc',
        0x10033530: 'msize',
        x(17): 'lock',
        x(18): 'unlock',
    }
    for k in (182, 184, 185, 186, 187, 355, 356, 357, 358, 359, 161):
        ops[x(k)] = k
    log = []
    steps = collections.Counter()
    alloc = []
    sizes = {}
    shader = 0x60010000
    texture = 0x60011000
    white = 0x60012000
    put(shader, shader + 0x100)
    put(texture, texture + 0x100)
    for i, (loc, op) in enumerate(
        [
            (0x1018931C, 'assemble'),
            (0x10189320, 'compile'),
            (shader + 0x100 + 12, 'shaderData'),
            (shader + 0x100 + 8, 'release'),
            (device + 0x100 + 364, 'vertex'),
            (device + 0x100 + 424, 'pixel'),
            (device + 0x100 + 92, 'texture'),
            (texture + 0x100 + 76, 'map'),
            (texture + 0x100 + 80, 'unmap'),
            (device + 0x100 + 28, 'caps'),
        ]
    ):
        put(loc, end + 32 + 16 * i)
        ops[end + 32 + 16 * i] = op
    shaders = []

    def hook(uc, addr, size, unused):
        sp = uc.reg_read(ESP)
        arg = lambda i: get(sp + 4 * i)
        op = ops[addr]
        v = 0
        pop = 0
        steps[op] += 1
        if op in ('new', 'malloc'):
            n = arg(1)
            assert n <= 65536
            alloc.append(n)
            v = 0x60020000 + len(alloc) * 0x2000
            sizes[v] = n
        elif op == 'msize':
            v = sizes[arg(1)]
        elif op in ('lock', 'unlock', 'atexit'):
            pass
        elif op == 'assemble':
            assert arg(2) == [164, 74, 144][steps[op] - 1]
            put(arg(6), shader)
            pop = 28
        elif op == 'compile':
            shaders.append(bytes(u.mem_read(arg(5), 40)).split(b'\0')[0].decode())
            put(arg(8), shader)
            pop = 40
            if arg(10):
                put(arg(10), 0x60013000)
        elif op == 'shaderData':
            v = 0x60014000
            pop = 4
        elif op == 'release':
            pop = 4
        elif op in ('pixel', 'vertex'):
            assert arg(1) == device
            put(arg(3), 0x60015000 + 16 * steps[op])
            pop = 12
        elif op == 'texture':
            assert arg(1) == device and [arg(i) for i in range(2, 8)] == [2, 2, 0, 0, 21, 1]
            put(arg(8), texture)
            pop = 36
        elif op == 'map':
            put(arg(3), 8)
            put(arg(3) + 4, white)
            pop = 20
        elif op == 'unmap':
            pop = 8
        elif op == 'caps':
            uc.mem_write(arg(2), bytes(304))
            put(arg(2) + 32, 128 if writes else 0)
            pop = 8
        elif op == 'aligned':
            assert arg(2) == 16 and arg(1) in (0x1400000, 0x4800000)
            v = mem if arg(1) == 0x1400000 else util
        elif op == 'mutex':
            v = 0x60000 + steps[op]
        elif op == 'version':
            pass
        elif op == 'set':
            v = arg(1)
            n = arg(3)
            assert n <= 0x4800000
            for offset in range(0, n, 0x100000):
                uc.mem_write(v + offset, bytes([arg(2) & 255]) * min(n - offset, 0x100000))
        elif op == 'viewport':
            assert arg(1) == device
            uc.mem_write(arg(2), struct.pack('<6I', 0, 0, 768, 1360, 0, 0x3F800000))
            pop = 8
        elif op == 'stop':
            uc.emu_stop()
            return
        elif op in (182, 184, 185, 186, 187, 161):
            log.append((op, arg(1), arg(2), arg(3)))
            return
        elif op in (356, 357, 358):
            pass
        else:
            raise RuntimeError(op)
        uc.reg_write(EAX, v)
        uc.reg_write(EIP, arg(0))
        uc.reg_write(ESP, sp + 4 + pop)

    for a in ops:
        u.hook_add(UC_HOOK_CODE, hook, begin=a, end=a)
    u.reg_write(ESP, stack)
    for pc in [
        0x10188520,
        0x101885B0,
        0x101885E0,
        0x10188600,
        0x10188630,
        0x10188660,
        0x10188690,
        0x1016A2FC,
    ]:
        u.reg_write(ESP, stack)
        put(stack, end)
        u.emu_start(pc, end, count=12000000)
        assert u.reg_read(EIP) == (0x1016A33E if pc == 0x1016A2FC else end), hex(pc)
    assert alloc == [4, 24, 32, 1212, 202, 28]
    assert [
        steps[k]
        for k in ('mutex', 'assemble', 'vertex', 'pixel', 'compile', 'texture', 'map', 'unmap', 'release')
    ] == [2, 3, 1, 7, 5, 1, 1, 1, 8]
    assert shaders == [
        'RenderGrayPixelShader',
        'RenderSepiaPixelShader',
        'RasterScrollShader',
        'AlphaBlurShader',
        'HSVPixelShader',
    ]
    assert words(white, 4) == [0xFFFFFFFF] * 4
    assert words(0x10928FE0, 3) == [device, 768, 1360]
    assert get(0x10378460) == get(0x10378464) and get(0x1037846C) & 255 == 1
    assert get(afp + 0x106B84) == afpu + 0x25180 and get(afpu + 0x25180) == 0x200
    assert get(afpu + 0x33B44) == 0x102AD1E0 and get(get(afpu + 0x26620) + 8) == 0x102AD26C
    assert [n for op, a, n, c in log if op == 184 and a == mem] == [8192] + [160] * 256
    assert [n if op == 184 else c for op, a, n, c in log if op in (184, 185) and a == util] == [
        12,
        4,
        72,
        12,
        16,
        24576,
        108,
        98304,
    ]
    assert get(0x103817D0 + 256 * 792) == 0x60002
    assert get(get(0x10378460) + 4) == 0x60001
    assert not get(get(0x103785E8) + 8) and get(0x103785E8 + 20) == 0xFFFFFFFF
    assert words(0x10929070, 2) == [768, 1360]

    def take():
        return struct.unpack('<I', native.read(4))[0]

    state = [take() for _ in range(17)]
    assert state == [
        768,
        1360,
        7,
        2048,
        1,
        24,
        24,
        0x30000000,
        4096,
        9,
        256,
        101,
        8192,
        2048,
        2048,
        2,
        int(writes),
    ], state
    stats = [take() for _ in range(6)]
    # Native malloc_size may use a different size class from the CRT fixture.
    assert stats[1] >= 1442
    stats[1] = 1442
    assert stats == words(get(0x10378460) + 8, 6)
    verified = 0

    def compare(label, ref):
        nonlocal verified
        size = take()
        assert size == len(ref), (label, size, len(ref))
        got = native.read(size)
        assert len(got) == size
        if got != ref:
            off = next(i for i in range(size) if ref[i] != got[i])
            raise AssertionError(
                f'{label}: first mismatch at {off}, original={ref[off:off+8].hex()} native={got[off:off+8].hex()}'
            )
        verified += size

    def fix(data, offset, value):
        struct.pack_into('<I', data, offset, value & 0xFFFFFFFF)

    def normalize(data, offset, base):
        fix(data, offset, struct.unpack_from('<I', data, offset)[0] - base)

    for arena, rows, size in ((mem, 1537, 1536 * 32), (util, 1929, 1928 * 64)):
        header = u.mem_read(arena, 60 + 8 * rows)
        assert get(arena) == x(354)
        fix(header, 0, 0)
        compare('heap records', header)
        payload = u.mem_read(arena + get(arena + 40), size)
        if arena == mem:
            for i in range(2048):
                normalize(payload, i * 4, mem)
        else:
            fix(payload, 8, 0)
            normalize(payload, 64, util)
            normalize(payload, 128 + 56, util)
        compare('heap contents', payload)
    compare('resources', u.mem_read(0x103817D0, 256 * 792))
    for ptr, n, stride, table in [
        (0x103B2FD8, 4096, 548, 0x1018A4E4),
        (0x103B2FD8 + 2244612, 4096, 548, 0x1018A4E4),
        (0x107FAFE0, 2048, 556, 0x1018A294),
    ]:
        buf = u.mem_read(ptr, n * stride)
        for i in range(n):
            assert get(ptr + i * stride) == table
            fix(buf, i * stride, 0)
        compare('layer/sprite records', buf)
    compare('names', u.mem_read(0x10953110, 2048 * 520))
    compare('draw buffers', u.mem_read(0x10929080, 2 * 86088))
    slots = get(0x103785E8 + 24)
    buf = u.mem_read(slots, 1212)
    for i in range(101):
        assert get(slots + 12 * i + 4) == 0x103785E8
        fix(buf, 12 * i + 4, 1)
    compare('slots', buf)
    compare('slot flags', u.mem_read(get(0x103785E8 + 16), 202))
    system = u.mem_read(afp + 0x1068A0, 140)
    normalize(system, 20, mem)
    compare('AFP globals', system)
    render = u.mem_read(afpu + 0x33AA0, 456)
    normalize(render, 88, util)
    normalize(render, 92, util)
    fix(render, 164, 0)
    compare('AFPU globals', render)
    control = u.mem_read(get(afpu + 0x26620), 12)
    fix(control, 8, 0)
    compare('utility system', control)
    package = u.mem_read(get(get(afpu + 0x341B0)), 72)
    normalize(package, 56, util)
    compare('default package', package)
    compare('slot work', u.mem_read(0x103785E8 + 28, 0x1180))
    return verified


def main():
    if not __debug__:
        raise RuntimeError('Assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    if args.report.exists() or any(
        args.report.resolve().is_relative_to((args.game_root / k).resolve())
        for k in ('data', 'modules', 'prop', 'dev')
    ):
        raise ValueError('Use a fresh report outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    native = io.BytesIO(subprocess.check_output([str(args.executable), '--snapshot'], timeout=45))
    measured = [paired(args, native, writes) for writes in (False, True)]
    assert not native.read(1) and measured[0] == measured[1]
    counts = dict(
        cases=len(measured),
        normalized_bytes_per_case=measured[0],
        streams=2048,
        sprites=8192,
        layers=2048,
        afp_allocations=257,
        utility_allocations=8,
        utility_frees=1,
    )
    report = dict(
        status='passed',
        hashes=hashes,
        **counts,
        limits='Original BM2D, AFP, AFPU and AVS instructions. Isolated Windows allocation, mutex, diagnostic log, bulk set and D3D9 shader/device calls. Native malloc size classes normalized. No rendering or hardware comparison.',
    )
    with args.report.open('x', encoding='utf8') as f:
        json.dump(report, f, indent=2)
        f.write('\n')
    print('PASS original BM2D bootstrap comparisons', counts)


if __name__ == '__main__':
    main()

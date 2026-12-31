"""Compare TEST scene 63 against isolated x86 SOUND OPTIONS updates and draw calls."""

import argparse
from collections import Counter, namedtuple
import hashlib
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
UP, DOWN, LEFT, RIGHT, ENTER, SERVICE, TEST = 1, 2, 4, 8, 16, 32, 64
Snapshot = namedtuple(
    'Snapshot',
    'selectedRow currentHandlerVA queuedHandlerVA callbackStep pendingStep queuedStepFlag '
    'handlerTicks stepTicks workingAttract workingFront workingWoofer ask choice '
    'savedAttract savedFront savedWoofer writes serviceChecks pop',
)


def original(raw):
    """Collect the batch and its reference snapshots without starting a process."""
    if not __debug__:
        raise RuntimeError('Assertions required')
    if hashlib.sha256(raw).hexdigest() != GAME:
        raise ValueError('Unexpected game revision')

    import pefile
    from unicorn import (
        Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE, UC_HOOK_MEM_READ,
        UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE,
    )
    from unicorn.x86_const import (
        UC_X86_REG_EAX as AX,
        UC_X86_REG_ECX as CX,
        UC_X86_REG_EDX as DX,
        UC_X86_REG_EIP as IP,
        UC_X86_REG_ESP as SP,
        UC_X86_REG_FPCW,
    )

    pe = pefile.PE(data=raw)
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    rw = UC_PROT_READ | UC_PROT_WRITE
    u.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage, rw)
    u.mem_write(base, pe.get_memory_mapped_image())
    code = pe.sections[0]
    code_size = (code.Misc_VirtualSize + 4095) & ~4095
    u.mem_protect(base + code.VirtualAddress, code_size, UC_PROT_READ | UC_PROT_EXEC)
    u.mem_map(0, 4096, rw)  # Constructor's FS:[0] exception-chain slot.
    page, pool, cabinet, publication = 0x40000000, 0x40000100, 0x40001000, 0x40002000
    font = 0x40003000
    stack, end = 0x4000E000, 0x4000F000
    u.mem_map(page, end - page, rw)
    u.mem_map(end, 4096, UC_PROT_EXEC | UC_PROT_READ)
    commands, expected, draws = [], [], []
    labels, sprites = [], []
    frames, counts = Counter(), Counter()
    allocations, saves, pops, checks = [], [], [], []

    def words(p, n):
        return struct.unpack(f'<{n}I', u.mem_read(p, 4 * n))

    def word(p):
        return words(p, 1)[0]

    def put(p, value):
        u.mem_write(p, struct.pack('<I', value))

    def call(pc, *args):
        u.reg_write(SP, stack)
        u.mem_write(stack, struct.pack(f'<{1 + len(args)}I', end, *args))
        try:
            u.emu_start(pc, end, count=20000)
        except Exception as exc:
            raise RuntimeError(f'{pc:08x} stopped at {u.reg_read(IP):08x}') from exc
        assert u.reg_read(IP) == end and u.reg_read(SP) == stack + 4 * (1 + len(args))
        return u.reg_read(AX)

    def hook(pc, fn, pop=0):
        def visit(uc, addr, size, ctx):
            sp = uc.reg_read(SP)
            result = fn(lambda i: word(sp + 4 * i))
            uc.reg_write(AX, result or 0)
            uc.reg_write(SP, sp + 4 + pop)
            uc.reg_write(IP, word(sp))

        u.hook_add(UC_HOOK_CODE, visit, begin=pc, end=pc)

    def allocate(a):
        ptr = pool + len(allocations) * 256
        assert a(1) in (20, 180, 72) and len(allocations) < 7
        allocations.append(a(1))
        return ptr

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def string(p):
        text, end_byte, _ = bytes(u.mem_read(p, 128)).partition(b'\0')
        assert end_byte
        return text

    def copy(a):
        name = string(a(3))
        assert len(name) < a(2) == 64
        u.mem_write(a(1), name + b'\0')

    def format_label(a):
        # The only variable formats on this page are a table string and
        # signed two-column levels. Keep the PE's exact bytes and padding.
        assert a(1) == 0x10A73710 and a(2) == 3000
        fmt = string(a(3))
        if fmt == b'%2s':
            text = fmt % string(word(a(4)))
        elif fmt == b'%2d':
            text = fmt % struct.unpack('<i', u.mem_read(a(4), 4))[0]
        else:
            assert b'%' not in fmt, fmt
            text = fmt
        u.mem_write(a(1), text + b'\0')
        return len(text)

    def capture_label(a):
        # Both 10076870 and 10076810 converge here, after the latter
        # installs the independent YES/NO color supplied through ESI.
        assert a(1) == font
        centered = word(font + 4)
        assert centered in (0, 1)
        r, g, b, alpha, x, y = struct.unpack('<4f2I', u.mem_read(font + 12, 24))
        argb = (int(alpha * 255) << 24) | (int(r * 255) << 16) | (int(g * 255) << 8) | int(b * 255)
        labels.append((x, y, argb, centered, string(0x10A73710)))

    def capture_sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append((a(2), a(3), a(5), string(a(1))))

    def capture_save(a):
        assert u.mem_read(u.reg_read(CX), 6) == b'sound\0'
        assert u.reg_read(DX) == cabinet + 200 and a(1) == 12
        assert (word(page + 156), word(callback + 40)) in ((7, 1), (8, 3))
        assert not saves and words(cabinet + 200, 3) == words(page + 140, 3)
        saves.append(words(cabinet + 200, 3))
        counts['save_requests'] += 1

    def capture_pop(a):
        assert u.reg_read(CX) == page and a(1) == 0
        pops.append(word(page + 52))
        counts['pop_requests'] += 1

    def capture_timed_check(a):
        row = word(page + 156)
        assert a(1) == 50 and row in (1, 2)
        position = word(0x1250C224 if row == 1 else 0x1250C220)
        checks.append((row, word(page + 52), position))
        counts['scale_requests' if row == 1 else 'phase_requests'] += 1

    def observe_offline_read(uc, access, addr, size, value, ctx):
        assert saves and addr == publication + 4 and size == 4
        counts['offline_checks'] += 1
        counts['scene_offline_checks'] += 1

    def forbidden(a):
        raise AssertionError(f'Unexpected service or mixer call at {u.reg_read(IP):08x}')

    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    # Inject already merged TEST masks. Keep the DCF60 prompt and button updates.
    hook(0x100DCD80, lambda a: u.mem_write(0x12477D3C, struct.pack('<3I', *masks)))
    hook(0x1002F9B6, format_label)
    hook(0x10076060, capture_label, 4)
    hook(0x1002AC30, capture_sprite, 24)
    hook(0x10052910, lambda a: 0)  # Attract and channel level sinks.
    hook(0x10052BA0, lambda a: 0, 4)
    hook(0x1006BC80, capture_timed_check)
    hook(0x10064760, capture_save)
    hook(0x10068190, capture_pop, 4)
    for pc in (0x100DD910, 0x100DD8A0, 0x100522F0, 0x10052240, 0x10053820, 0x1006AF80):
        hook(pc, forbidden)

    assert not word(0x10A71F9C)
    put(0x10A71078, cabinet)
    put(0x12477E60, publication)
    put(publication + 4, 5)  # Offline. The original 100DCAE0 runs on each save.
    u.mem_protect(publication, 4096, UC_PROT_READ)
    u.hook_add(UC_HOOK_MEM_READ, observe_offline_read, begin=publication, end=publication + 7)
    put(0x12477E90, font)
    u.reg_write(UC_X86_REG_FPCW, 0x27F)
    # Common TEST colors, scene row table, then SOUND OPTIONS colors.
    for pc in (0x101856A0, 0x101856D0, 0x101869A0, 0x10186B00, 0x10186B30, 0x10186B60):
        call(pc)
    handlers = tuple(word(0x10372540 + 24 * i) for i in range(9))
    assert not handlers[5] and len(set(handlers)) == 9
    case = ''
    callback = 0
    opening = masks = (0, 0, 0)

    def reset(name, levels=(5, 12, 17), signs=(1, 1)):
        nonlocal case, callback, opening
        case, opening = name, levels
        assert case not in frames
        commands.append('reset ' + ' '.join(map(str, (*levels, *signs))))
        allocations.clear()
        counts['scene_offline_checks'] = 0
        saves.clear()
        pops.clear()
        checks.clear()
        u.mem_write(page, bytes(4096))
        u.mem_write(font, bytes(36))
        u.mem_write(cabinet + 200, struct.pack('<3I', *levels))
        u.mem_write(0x10375EBC, struct.pack('<2i', *signs))
        u.reg_write(AX, page)
        assert call(0x100D2510) == page and word(page) == 0x1029152C
        assert word(word(page) + 44) == 0x10068190
        assert word(word(page) + 64) == 0x100D23C0
        u.reg_write(CX, page)
        assert call(0x100D2570, 0) & 255
        callback = word(page + 152)
        assert allocations == [20, 180, 180, 180, 180, 180, 72]
        assert word(callback) == page and word(callback + 8) == handlers[0]
        assert words(page + 128, 6) == levels * 2

    def step(pressed=0, held=0, repeated=0):
        nonlocal masks
        assert not pops
        masks = pressed, held, repeated
        commands.append(f'step {pressed} {held} {repeated}')
        frames[case] += 1
        previous = word(page + 156)
        labels.clear()
        sprites.clear()
        u.reg_write(CX, page)
        call(0x100D1CE0, 0, 0)  # DCF60 then DEC0, including both tick increments.
        row = word(page + 156)
        state = Snapshot(
            row, word(callback + 8), word(callback + 32), *words(callback + 40, 2),
            u.mem_read(callback + 48, 1)[0], *words(callback + 52, 2),
            *words(page + 140, 3), *words(page + 92, 2),
            *words(cabinet + 200, 3), len(saves), counts['scene_offline_checks'], len(pops),
        )
        assert word(page + 52) == frames[case] and words(0x12477D3C, 3) == masks
        assert state.currentHandlerVA == handlers[previous] and row != 5
        assert state.queuedHandlerVA == (handlers[row] if row != previous else 0)
        assert words(cabinet + 200, 3) == (saves[0] if saves else opening)
        assert counts['offline_checks'] == counts['save_requests']
        counts['handler_changes'] += int(row != previous)
        expected.append((f'{case} frame {frames[case]} ({commands[-1]})', state))
        # Timed notices come from update. Keep them ahead of the draw pass,
        # including the frame on which the owner requests a pop.
        counts['update_labels'] += len(labels)
        for *_, text in labels:
            assert text in (b'NOW SAVING', b'NO MODIFICATION')
            counts['saving_notices' if text == b'NOW SAVING' else 'discard_notices'] += 1
        u.reg_write(CX, page)
        call(0x100D23C0)
        assert labels and sprites
        counts['labels'] += len(labels)
        counts['sprites'] += len(sprites)
        counts['prompt_draws'] += state.ask
        draws.append((tuple(labels), tuple(sprites)))
        return state

    def hit(key):
        return step(key, key, key)

    def repeat(key):
        return step(0, key, key)

    def move_rows(key, count):
        for _ in range(count):
            hit(key)

    reset('navigation')
    step()
    for key, rows in ((DOWN, (1, 2, 3, 4, 6, 7, 8, 0)), (UP, (8, 7, 6, 4, 3, 2, 1, 0))):
        for row in rows:
            move = hit(key)
            assert move.selectedRow == row and move.queuedStepFlag
            assert step().handlerTicks == 1
    for _ in range(8):
        repeat(TEST)
    assert step().selectedRow == 0

    reset('clamps', (0, 0, 0))
    for moves, limit, field in ((0, 10, 'workingAttract'), (3, 30, 'workingFront'), (1, 30, 'workingWoofer')):
        move_rows(DOWN, moves)
        assert getattr(step(RIGHT, RIGHT), field) == 0
        assert getattr(hit(LEFT), field) == 0
        for value in range(1, limit + 1):
            assert getattr(repeat(RIGHT), field) == value
        assert getattr(repeat(RIGHT), field) == limit
        assert getattr(repeat(SERVICE), field) == limit
        for value in reversed(range(limit)):
            assert getattr(repeat(LEFT), field) == value
        assert getattr(repeat(LEFT), field) == 0
        if field == 'workingAttract':
            assert hit(SERVICE).workingAttract == 1 and repeat(SERVICE).workingAttract == 2
        else:
            step(SERVICE, SERVICE)
            assert getattr(repeat(SERVICE), field) == 0

    for front, woofer in itertools.product((-1, 1), repeat=2):
        reset(f'service {front} {woofer}', signs=(front, woofer))
        move_rows(DOWN, 3)
        assert repeat(SERVICE).workingFront == 12 + front
        assert hit(SERVICE).workingFront == 12 + front
        assert step(0, SERVICE).workingFront == 12 + front
        assert repeat(SERVICE).workingFront == 12
        hit(DOWN)
        assert hit(SERVICE).workingWoofer == 17
        assert repeat(SERVICE).workingWoofer == 17 - woofer
        assert repeat(RIGHT | SERVICE).workingWoofer == 18 - woofer
        hit(UP)
        assert repeat(SERVICE).workingFront == 12 - front
        hit(SERVICE)
        hit(DOWN)
        assert repeat(SERVICE).workingWoofer == 18 - 2 * woofer

    reset('button priority', (10, 30, 30))
    assert step(DOWN, DOWN).selectedRow == 0
    assert repeat(UP | TEST).selectedRow == 1
    move_rows(DOWN, 2)
    # Navigation wins over a SERVICE press. The next repeat still moves up.
    assert step(SERVICE, SERVICE | DOWN, SERVICE | DOWN).selectedRow == 4
    hit(UP)
    hit(LEFT)
    assert repeat(SERVICE).workingFront == 30
    assert step(SERVICE, SERVICE | LEFT, SERVICE | LEFT).workingFront == 30
    assert repeat(SERVICE).workingFront == 29

    reset('scale and phase')
    hit(DOWN)
    for row, positions, threshold in ((1, 8, 45), (2, 2, 120)):
        checks.clear()
        assert step().pendingStep == 1
        first = frames[case] + 1
        for _ in range(positions * (threshold + 1) + threshold):
            step()
        assert checks == [(row, first + i * (threshold + 1), i % positions) for i in range(positions + 1)]
        # Movement on the threshold tick replaces the pending timer transition.
        move = hit(DOWN)
        assert move.stepTicks == threshold + 1 and move.pendingStep == 0 and move.queuedHandlerVA
    step()

    def finish(timed_step, final_step, saving):
        if saving:
            state = step()
            assert saves == [words(page + 140, 3)] and state.pendingStep == timed_step
        if timed_step:
            for tick in range(1, 122):
                state = hit(DOWN) if tick in (1, 120, 121) else step()
                assert state.callbackStep == timed_step and state.stepTicks == tick
                assert state.queuedStepFlag == (tick == 121)
            assert state.pendingStep == final_step
        assert step().callbackStep == final_step and pops == [frames[case]]
        assert len(saves) == int(saving)

    for key, name in ((ENTER, 'enter'), (SERVICE, 'service')):
        reset(f'factory and save with {name}')
        move_rows(UP, 3)
        assert repeat(key).workingAttract == opening[0]
        hit(key)
        assert words(page + 140, 3) == (10, 20, 20)
        hit(DOWN)
        repeat(key)
        assert hit(key).pendingStep == 1 and not saves
        finish(4, 5, True)

    reset('save unchanged')
    move_rows(UP, 2)
    step(ENTER, ENTER)
    finish(4, 5, True)

    for undo in (False, True):
        reset('exit restored' if undo else 'exit unchanged')
        if undo:
            hit(LEFT)
            hit(RIGHT)
        hit(UP)
        hit(SERVICE if undo else ENTER)
        assert step().pendingStep == 8
        finish(0, 8, False)

    # Change one word at a time. Exercise default NO, both arrows, TEST and
    # a simultaneous ENTER edge where the choice toggle wins over confirmation.
    for name, row, toggles, confirm in (
        ('attract, default no', 0, (), ENTER),
        ('front, left to yes', 3, (LEFT,), SERVICE),
        ('woofer, right to yes', 4, (RIGHT,), ENTER),
        ('attract, test to yes', 0, (TEST,), SERVICE),
        ('woofer, back to no', 4, (LEFT, RIGHT), SERVICE),
    ):
        reset(f'changed exit {name}')
        move_rows(DOWN, row)
        hit(LEFT)
        move_rows(UP, row + 1)
        assert hit(confirm).pendingStep == 1
        prompt = step()
        assert prompt.ask == prompt.choice == 1 and prompt.pendingStep == 2
        assert repeat(confirm).ask
        saving = False
        for toggle in toggles:
            choice = step(ENTER, ENTER | TEST, ENTER | TEST) if toggle == TEST else hit(toggle)
            saving = not saving
            assert choice.ask and choice.choice == int(not saving)
        answer = hit(confirm)
        assert not answer.ask and answer.pendingStep == (3 if saving else 7) and not saves
        finish(6 if saving else 7, 8, saving)

    del counts['scene_offline_checks']
    totals = dict(scenes=len(frames), snapshots=len(expected), draws=len(draws), frames=frames, **counts)
    return commands, expected, draws, totals


def describe_record(fmt, encoded):
    """Decode one divergent record without assuming equal text lengths."""
    size = struct.calcsize(fmt)
    try:
        raw = bytes.fromhex(encoded)
    except ValueError:
        return f'invalid hex {encoded[:64]!r}'
    if len(raw) < size:
        return f'truncated header {encoded!r}'
    x, y, *style = struct.unpack_from(fmt, raw)
    text, nul, _ = raw[size:].partition(b'\0')
    if not nul:
        return f'unterminated text {text[:64]!r}'
    details = f'ARGB={style[0]:08x} centered={style[1]}' if len(style) == 2 else f'level={style[0]}'
    return f'{text!r} at ({x}, {y}) {details}'


def check_draw(context, draw, line):
    # The page interleaves button draws and text. The wire format groups the
    # two streams, preserving the order within each, including empty labels.
    labels, sprites = draw
    offset = 0
    for kind, fmt, entries in (('label', '<4I', labels), ('sprite', '<3I', sprites)):
        for index, (*fields, text) in enumerate(entries):
            record = (struct.pack(fmt, *fields) + text + b'\0').hex()
            if not line.startswith(record, offset):
                native = line[offset:]
                if native[:len(record)].lower() == record:
                    raise AssertionError(f'{context} {kind} {index} expected lowercase hex')
                raise AssertionError(
                    f'{context} {kind} {index} at byte {offset // 2}, '
                    f'original {describe_record(fmt, record)}, native {describe_record(fmt, native)}'
                )
            offset += len(record)
    if offset != len(line):
        raise AssertionError(f'{context} extra draw data at byte {offset // 2}, {line[offset:offset + 96]!r}')


def compare(executable, module, raw):
    commands, expected, draws, counts = original(raw)
    batch = '\n'.join(commands) + '\n'

    def run(mode):
        lines = subprocess.check_output(
            [executable, mode, str(module)], text=True, input=batch, timeout=30
        ).splitlines()
        if len(lines) != len(expected):
            raise AssertionError(f'{mode} expected {len(expected)} step snapshots, received {len(lines)}')
        return lines

    for (context, reference), line in zip(expected, run('--batch'), strict=True):
        fields = line.split()
        if len(fields) != len(reference):
            raise AssertionError(f'{context} expected {len(reference)} fields, received {line!r}')
        for name, value, native in zip(Snapshot._fields, reference, fields, strict=True):
            if str(value) != native:
                raise AssertionError(f'{context} {name} original {value}, native {native}')
    for (context, _), draw, line in zip(expected, draws, run('--draw'), strict=True):
        check_draw(context, draw, line)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game-root', 'dependencies', 'executable', 'report'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    root = args.game_root.resolve(strict=True)
    executable = args.executable.resolve(strict=True)
    if executable.is_relative_to(root) or not executable.is_file() or executable.suffix.lower() == '.dll':
        raise ValueError('Use a native test executable outside the original game directory')
    if args.report.exists() or args.report.resolve().is_relative_to(root):
        raise ValueError('Use a new report outside the original game directory')
    module = root / 'modules/reflecbeat.dll'
    sys.path.insert(0, str(args.dependencies.resolve(strict=True)))
    counts = compare(executable, module, module.read_bytes())
    with args.report.open('x', encoding='utf8') as f:
        json.dump(
            dict(
                status='passed',
                game_sha256=GAME,
                **counts,
                limits='Isolated scene 63 with merged TEST masks and offline service state 5. '
                'Compares 19 fields including save, service-check and pop timing, plus labels and sprites. The fixture formats '
                'the PE strings and decimal levels at the CRT boundary. Timed audio requests '
                'are original-side observations. No playback, persistence, pixels, service access or scene dispatch.',
            ),
            f,
            indent=2,
        )
        f.write('\n')
    print(
        'PASS original TEST sound options', counts['scenes'], 'scenes,', counts['snapshots'], 'snapshots,',
        counts['labels'], 'labels,', counts['sprites'], 'sprites',
    )


if __name__ == '__main__':
    main()

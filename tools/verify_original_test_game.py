"""Compare TEST scene 64 against isolated x86 GAME OPTIONS updates and draw calls."""

import argparse
from collections import Counter, namedtuple
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

if __package__:
    from .verify_original_test_sound import check_draw
else:
    from verify_original_test_sound import check_draw

GAME = 'ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8'
UP, DOWN, LEFT, RIGHT, ENTER, SERVICE, TEST = 1, 2, 4, 8, 16, 32, 64
Snapshot = namedtuple(
    'Snapshot',
    'row currentVA queuedVA step pendingStep queuedFlag handlerTicks stepTicks '
    'W0 W1 W2 W3 W4 W5 W6 W7 W8 W9 W10 W11 ask choice writes pop',
)


def original(raw):
    """Generate both reference streams without loading the DLL or starting a process."""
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

    pe = pefile.PE(data=raw, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    u = Uc(UC_ARCH_X86, UC_MODE_32)
    rw = UC_PROT_READ | UC_PROT_WRITE
    u.mem_map(base, pe.OPTIONAL_HEADER.SizeOfImage, rw)
    u.mem_write(base, pe.get_memory_mapped_image())
    code = pe.sections[0]
    code_size = (code.Misc_VirtualSize + 4095) & ~4095
    u.mem_protect(base + code.VirtualAddress, code_size, UC_PROT_READ | UC_PROT_EXEC)
    u.mem_map(0, 4096, rw)  # Factory's FS:[0] exception chain.
    page, cabinet, publication, font = 0x40000000, 0x40001000, 0x40002000, 0x40003000
    stack, end = 0x4000E000, 0x4000F000
    u.mem_map(page, end - page, rw)
    u.mem_map(end, 4096, UC_PROT_READ | UC_PROT_EXEC)
    commands, expected, draws = [], [], []
    frames, counts = Counter(), Counter()
    labels, sprites = [], []
    allocations, saves, pops, effects = [], [], [], []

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
            raise RuntimeError(f'{case} {pc:08x} stopped at {u.reg_read(IP):08x}') from exc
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
        index = len(allocations)
        assert a(1) == (232, 20, 180, 180, 180, 180, 180, 72)[index]
        allocations.append(a(1))
        return page + 256 * index

    def clear(a):
        assert a(2) == 0 and a(3) == 64
        u.mem_write(a(1), bytes(64))
        return a(1)

    def string(p):
        text, nul, _ = bytes(u.mem_read(p, 128)).partition(b'\0')
        assert nul
        return text

    def copy(a):
        name = string(a(3))
        assert len(name) < a(2) == 64
        u.mem_write(a(1), name + b'\0')

    def format_time(a):
        # 10092950 supplies both signed arguments. Preserve the PE's multibyte suffix.
        assert a(1) == 0x124CC158 and a(2) == 64 and a(3) == 0x10235628
        hh, mm = struct.unpack('<2i', u.mem_read(u.reg_read(SP) + 16, 8))
        text = string(a(3)) % (hh, mm)
        assert len(text) < a(2)
        u.mem_write(a(1), text + b'\0')
        return len(text)

    def format_label(a):
        assert a(1) == 0x10A73710 and a(2) == 3000
        fmt = string(a(3))
        if fmt == b'%s':
            text = string(word(a(4)))
        else:
            assert b'%' not in fmt, fmt
            text = fmt
        u.mem_write(a(1), text + b'\0')
        return len(text)

    def capture_label(a):
        assert a(1) == font and word(font) == 2 and not word(font + 8)
        centered = word(font + 4)
        assert centered in (0, 1)
        r, g, b, alpha, x, y = struct.unpack('<4f2I', u.mem_read(font + 12, 24))
        argb = (int(alpha * 255) << 24) | (int(r * 255) << 16) | (int(g * 255) << 8) | int(b * 255)
        labels.append((x, y, argb, centered, string(0x10A73710)))

    def capture_sprite(a):
        assert a(4) == 0x3F800000 and not a(6)
        sprites.append((a(2), a(3), a(5), string(a(1))))

    def capture_save(a):
        assert string(u.reg_read(CX)) == b'game'
        assert u.reg_read(DX) == cabinet + 20 and a(1) == 32
        row = word(page + 228)
        assert (row, word(callback + 40)) in ((10, 1), (11, 3))
        # Both routes publish all twelve words to RAM but persist only W4..W11.
        saved = words(cabinet + 4, 12)
        assert not saves and saved == words(page + 176, 12)
        saves.append(saved)
        counts['save_requests'] += 1
        counts['direct_saves' if row == 10 else 'prompt_saves'] += 1

    def capture_pop(a):
        assert u.reg_read(CX) == page and a(1) == 0 and not pops
        pops.append(word(page + 52))
        counts['pop_requests'] += 1

    def observe_offline_read(uc, access, addr, size, value, ctx):
        assert saves and addr == publication + 4 and size == 4
        # The direct save alone checks whether the language changed. Both
        # routes check the shop settings before consulting offline state.
        requests = []
        if opening[9:11] != saves[0][9:11]:
            requests.append('shop')
        if word(page + 228) == 10 and opening[8] != saves[0][8]:
            requests.append('language')
        assert effects == requests, (case, effects, requests)
        for request in effects:
            counts[request + '_refresh_requests'] += 1
        effects.clear()
        counts['offline_checks'] += 1

    def forbidden(a):
        raise AssertionError(f'Unexpected online call at {u.reg_read(IP):08x}')

    hook(0x1002F35D, allocate)
    hook(0x10033A90, clear)
    hook(0x100307FE, copy)
    # Bypass input collection only. The original prompt and button updates still run.
    hook(0x100DCD80, lambda a: u.mem_write(0x12477D3C, struct.pack('<3I', *masks)))
    hook(0x1002F823, format_time)
    hook(0x1002F9B6, format_label)
    hook(0x10076060, capture_label, 4)
    hook(0x1002AC30, capture_sprite, 24)
    hook(0x10064760, capture_save)
    hook(0x100A7040, lambda a: effects.append('shop'))
    hook(0x100D71C0, lambda a: effects.append('language'))
    hook(0x10068190, capture_pop, 4)
    for pc in (0x100B0060, 0x100AFFF0, 0x100DD910, 0x100DD8A0):
        hook(pc, forbidden)

    assert words(0x1036C738, 3) == (64, 4, 0x10002ED0)
    assert not word(0x10A71F9C)
    put(0x10A71078, cabinet)
    put(0x12477E60, publication)
    put(publication + 4, 5)
    u.mem_protect(publication, 4096, UC_PROT_READ)
    u.hook_add(UC_HOOK_MEM_READ, observe_offline_read, begin=publication, end=publication + 7)
    put(0x12477E90, font)
    u.reg_write(UC_X86_REG_FPCW, 0x27F)
    case = 'initializers'
    callback = 0
    opening = masks = ()
    # Shared TEST colors and the GAME OPTIONS selection, default and normal colors.
    for pc in (0x101856A0, 0x101856D0, 0x10185EC0, 0x10185E90, 0x10185EF0):
        call(pc)

    # Row zero's id and title are already in .data. 10185C60 initializes the
    # remaining fields. 100D7CF0 can reveal language but never hides it again.
    assert words(0x10372318, 2) == (0, 0x102552D8)
    call(0x10185C60)
    table = bytes(u.mem_read(0x10372318, 12 * 24))
    handlers = tuple(word(0x10372320 + 24 * i) for i in range(12))
    assert not handlers[8] and len(set(handlers)) == 12

    def reset(name, region, clock_ready, settings):
        nonlocal case, callback, opening
        case, opening = name, settings
        assert case not in frames and len(opening) == 12
        commands.append('reset ' + ' '.join(map(str, (region, clock_ready, *opening))))
        allocations.clear()
        saves.clear()
        pops.clear()
        effects.clear()
        u.mem_write(page, bytes(4096))
        u.mem_write(font, bytes(36))
        u.mem_write(cabinet + 4, struct.pack('<12IB', *opening, clock_ready))
        put(0x12478FF0, region)
        u.mem_write(0x10372318, table)
        assert call(0x10002ED0) == page and word(page) == 0x10290E84
        assert word(word(page) + 44) == 0x10068190
        assert words(word(page) + 52, 4) == (0x100D7CF0, 0x100D73C0, 0x100D7870, 0x100D78C0)
        defaults = words(page + 176, 12)
        assert defaults == words(page + 128, 12)
        u.reg_write(CX, page)
        assert call(0x100D7CF0, 0) & 255
        callback = word(page + 224)
        assert len(allocations) == 8 and word(callback) == page and word(callback + 8) == handlers[0]
        assert words(page + 128, 24) == opening * 2 and not word(page + 228)
        return defaults

    def step(pressed=0, held=0, repeated=0):
        nonlocal masks
        assert not pops
        masks = pressed, held, repeated
        commands.append(f'step {pressed} {held} {repeated}')
        frames[case] += 1
        context = f'{case} frame {frames[case]} ({commands[-1]})'
        previous = word(page + 228)
        labels.clear()
        sprites.clear()
        u.reg_write(CX, page)
        call(0x100D7870, 0, 0)
        row = word(page + 228)
        working = words(page + 176, 12)
        state = Snapshot(
            row, word(callback + 8), word(callback + 32), *words(callback + 40, 2),
            u.mem_read(callback + 48, 1)[0], *words(callback + 52, 2),
            *working, *words(page + 92, 2), len(saves), len(pops),
        )
        assert word(page + 52) == frames[case] and words(0x12477D3C, 3) == masks
        assert state.currentVA == handlers[previous] and row not in (2, 3, 8), context
        assert state.queuedVA == (handlers[row] if row != previous else 0), context
        assert words(page + 128, 12) == opening
        assert words(cabinet + 4, 12) == (saves[0] if saves else opening)
        assert not effects and counts['offline_checks'] == counts['save_requests'], context
        if pops:
            assert pops == [frames[case]]
        counts['handler_changes'] += int(row != previous)
        expected.append((context, state))
        # Preserve update notices before the draw pass, even on transition ticks.
        for *_, text in labels:
            if text == b'NOW SAVING':
                counts['saving_notices'] += 1
            elif text == b'NO MODIFICATION':
                counts['discard_notices'] += 1
            else:
                assert text == string(0x102554B8) and row == 5 and state.step == 1
                counts['clock_warnings'] += 1
        u.reg_write(CX, page)
        call(0x100D78C0)
        assert labels and sprites
        counts['labels'] += len(labels)
        counts['sprites'] += len(sprites)
        counts['prompt_draws'] += state.ask
        draws.append((tuple(labels), tuple(sprites)))
        return state

    exercise(reset, step)
    assert counts['offline_checks'] == counts['direct_saves'] + counts['prompt_saves']
    totals = dict(scenes=len(frames), snapshots=len(expected), draws=len(draws), frames=frames, **counts)
    return commands, expected, draws, totals


def exercise(reset, step):
    """Drive the reference with merged TEST masks. All comparison data comes from x86."""
    # The leading words are copied and compared too, even though the writer
    # only receives the trailing eight. Include unsigned values above INT_MAX.
    opening = (0x80000001, 0xFFFFFFFF, 7, 6, 0, 0, 1, 2, 0, 0, 1435, 0)
    enabled = (*opening[:9], 1, *opening[10:])

    def hit(key):
        return step(key, key, key)

    def repeat(key):
        return step(0, key, key)

    def move(key, count):
        for _ in range(count):
            hit(key)

    for region in range(4):
        for close in (0, 1):
            reset(f'navigation region {region} close {close}', region, 1, enabled if close else opening)
            assert step().row == 0
            rows = [1, 4, 5]
            if close:
                rows.append(6)
            if region in (1, 2):
                rows.append(7)
            rows.extend((9, 10, 11))
            for key, route in ((DOWN, rows), (UP, rows[::-1])):
                for row in (*route, 0):
                    moved = hit(key)
                    assert moved.row == row and moved.queuedFlag
                    assert step().handlerTicks == 1
            for row in (*rows, 0):
                assert repeat(TEST).row == row

    reset('button priority', 2, 1, enabled)
    assert step(DOWN, DOWN).row == step(0, DOWN).row == 0
    # Navigation beats edits, factory reset and confirmation on every visible row.
    for row in (1, 4, 5, 6, 7, 9, 10, 11, 0):
        state = hit(TEST | UP | LEFT | ENTER | SERVICE)
        assert state.row == row and state[8:20] == enabled and state.pendingStep == 0
    assert repeat(UP | DOWN).row == 1
    assert hit(UP | RIGHT | SERVICE).row == 0

    reset('rounds and continuations', 0, 1, opening)
    for row, field, limit in ((0, 'W4', 3), (1, 'W5', 3), (4, 'W11', 7)):
        if row:
            assert hit(DOWN).row == row
        assert getattr(step(RIGHT, RIGHT), field) == 0
        assert getattr(step(0, RIGHT), field) == 0
        assert getattr(step(SERVICE, SERVICE), field) == 0
        assert getattr(hit(ENTER), field) == 0
        for i in range(limit):
            assert getattr(repeat(LEFT), field) == limit - 1 - i
        for i in range(limit):
            assert getattr(repeat(RIGHT), field) == (i + 1) % limit
        assert getattr(hit(SERVICE), field) == 1
        assert getattr(repeat(SERVICE | LEFT), field) == 2
        assert getattr(repeat(LEFT | RIGHT), field) == 3 % limit

    reset('shop close visibility and midnight', 1, 1, opening)
    move(DOWN, 3)
    assert hit(LEFT).W9 == 1 and hit(DOWN).row == 6
    assert hit(RIGHT).W10 == 0 and repeat(LEFT).W10 == 1435
    assert repeat(LEFT | SERVICE).W10 == 0
    for minutes in range(5, 1440, 5):
        assert repeat(RIGHT).W10 == minutes
    assert hit(UP).row == 5 and repeat(SERVICE).W9 == 0
    assert hit(DOWN).row == 7 and hit(UP).row == 5
    assert hit(RIGHT).W9 == 1 and hit(DOWN).row == 6
    assert step().W10 == 1435

    # The round display table is wider than the edit cycle. An opening time
    # off the five-minute grid also distinguishes subtraction from reset to zero.
    reset('opening round indices and odd minutes', 2, 1, (*enabled[:4], 3, 4, *enabled[6:10], 2, 6))
    step()
    assert hit(RIGHT).W4 == 0
    hit(DOWN)
    assert hit(LEFT).W5 == 3 and hit(RIGHT).W5 == 0
    move(DOWN, 3)
    assert hit(LEFT).W10 == 1437 and hit(RIGHT).W10 == 0

    def timed(active, following):
        # The threshold tests the old counter. Inputs on both sides of the
        # threshold must leave the active handler and the delay intact.
        for tick in range(1, 122):
            state = hit(DOWN | ENTER) if tick in (1, 120, 121) else step()
            assert state.step == active and state.stepTicks == tick
            assert state.queuedFlag == (tick == 121) and not state.pop
        assert state.pendingStep == following

    reset('clock not ready', 3, 0, enabled)
    move(DOWN, 3)
    assert hit(LEFT).W9 == 0  # Disabling is allowed with an unset clock.
    assert repeat(SERVICE).pendingStep == 1
    timed(1, 0)
    assert hit(DOWN).row == 9
    assert hit(UP).row == 5 and hit(RIGHT).pendingStep == 1
    timed(1, 0)
    assert step().W9 == 0

    # Include every valid string index on entry. The language iterator
    # filters these through 10065140 even when the opening choice is unavailable.
    for region in (1, 2):
        for language in range(5):
            settings = (*opening[:8], language, *opening[9:])
            for key in (LEFT, RIGHT):
                reset(f'language region {region} index {language} key {key}', region, 1, settings)
                move(UP, 4)
                assert step().row == 7
                value = hit(key).W8
                assert value in ((0, 2) if region == 2 else (0,))
                assert repeat(SERVICE).W8 == (2 - value if region == 2 else 0)
                assert repeat(LEFT | RIGHT).W8 == value

    def finish(active, final, saving):
        if saving:
            write = step()
            assert write.writes == 1 and write.pendingStep == active
        if active:
            timed(active, final)
        done = step()
        assert done.step == final and done.pop == 1 and done.writes == int(saving)

    factory = {}
    for region in range(4):
        factory[region] = reset(f'factory and save region {region}', region, 1, enabled)
        key = ENTER if region % 2 == 0 else SERVICE
        move(UP, 3)
        assert repeat(key)[8:20] == enabled
        assert hit(key)[8:20] == factory[region]
        assert hit(DOWN).row == 10
        assert not repeat(key).queuedFlag
        assert hit(key).pendingStep == 1
        finish(6, 7, True)

    reset('save unchanged', 3, 0, opening)
    move(UP, 2)
    assert step(ENTER, ENTER).pendingStep == 1
    finish(6, 7, True)

    for undo in (False, True):
        reset('exit restored' if undo else 'exit unchanged', 0, 1, opening)
        if undo:
            hit(LEFT)
            hit(RIGHT)
        assert hit(UP).row == 11
        assert hit(SERVICE if undo else ENTER).pendingStep == 1
        assert step().pendingStep == 10
        finish(0, 10, False)

    # Isolate each compared word by applying factory settings to an opening
    # that differs from the factory in exactly one place, including hidden rows.
    defaults = factory[2]
    reset('factory unchanged', 2, 1, defaults)
    move(UP, 3)
    assert hit(ENTER)[8:20] == defaults
    move(DOWN, 2)
    hit(ENTER)
    assert step().pendingStep == 10
    finish(0, 10, False)
    for index in range(12):
        settings = list(defaults)
        settings[index] = 3 if index in (6, 7) else int(not settings[index])
        reset(f'prompt W{index}', 2, 1, tuple(settings))
        move(UP, 3)
        hit(ENTER)
        move(DOWN, 2)
        assert hit(ENTER).pendingStep == 1
        assert step().ask

    # One edit per scene. Prompt arrows and TEST take priority over a
    # simultaneous confirmation. Repeating an action without an edge cannot accept.
    for name, moves, toggles, key in (
        ('round default no', 0, (), ENTER),
        ('local round yes', 1, (LEFT,), SERVICE),
        ('continuations back to no', 2, (LEFT, RIGHT), SERVICE),
        ('shop close yes', 3, (RIGHT,), ENTER),
        ('close time yes', 4, (TEST,), SERVICE),
        ('language yes', 5, (LEFT,), ENTER),
    ):
        reset(f'changed exit {name}', 2, 1, enabled)
        move(DOWN, moves)
        hit(RIGHT)
        move(UP, moves + 1)
        assert hit(key).pendingStep == 1
        prompt = step()
        assert prompt.ask == prompt.choice == 1 and prompt.pendingStep == 2
        assert repeat(key).ask and hit(DOWN).ask
        saving = False
        for toggle in toggles:
            state = step(ENTER, ENTER | TEST, ENTER | TEST) if toggle == TEST else repeat(toggle)
            saving = not saving
            assert state.ask and state.choice == int(not saving)
        answer = hit(key)
        assert not answer.ask and not answer.writes and answer.pendingStep == (3 if saving else 9)
        finish(8 if saving else 9, 10, saving)


def compare(executable, module, raw):
    commands, expected, draws, counts = original(raw)
    batch = '\n'.join(commands) + '\n'

    def run(mode):
        try:
            with tempfile.TemporaryDirectory(prefix='test-game-') as directory:
                lines = subprocess.check_output(
                    [executable, mode, str(module)], text=True, input=batch, cwd=directory, timeout=30
                ).splitlines()
        finally:
            if hashlib.sha256(module.read_bytes()).hexdigest() != GAME:
                raise RuntimeError(f'Original module changed during {mode}')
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
                limits='Isolated scene 64 with merged TEST masks and offline service state 5. '
                'Compares 24 fields per update and ordered label and sprite bytes per draw. '
                'CRT formatting uses original byte strings. Cabinet writes, shop and language '
                'refresh requests and pops are memory sinks. No persistence, hardware, service '
                'access, pixel comparison, teardown or scene dispatch.',
            ),
            f,
            indent=2,
        )
        f.write('\n')
    print(
        'PASS original TEST game options', counts['scenes'], 'scenes,', counts['snapshots'], 'snapshots,',
        counts['labels'], 'labels,', counts['sprites'], 'sprites',
    )


if __name__ == '__main__':
    main()

"""Compare isolated EA3 primary tracker instructions with a native --batch CLI.

One independent case per line. Fields are space-separated decimal integers
except the command and committed action letters. Times are unsigned 64-bit
milliseconds. Admission, s0, result and fallback are signed, other words u32.

P time limit ecenable eclimit
  Attribute bytes are hex. A dash omits a field and an underscore is empty.
  Compare the four words produced by the original AVS XML and EA3 readers.
S row now armed lifetime value1 seconds1 value2 seconds2
  Deliver an isolated result callback followed by the actual bit 9 event.
W now armed last start end
  Deliver the original row 2 reschedule event (bit 11).
  S and W compare the machine transition, mask, callback fields, both
  deadlines and the event at the head of the timer queue.
E row bit mask admission option3 now expiry armed ready s0 s1 s2
  -> result fallback action state notice error mask signals ready flag retry timeout retryAt
  Dispatch one already delivered event. Start with packed state 0x80000000
  for row 0, 0x80000001 for row 1, or 2 for row 2. Global bit indices are
  6 (a), 7 (g), 8 (j), 9 (d or k), 10 (L). The machine column is bit - 6.
  Seed primary +112 with mask. Tracker +36 starts at 2, +40 and +308 at 0,
  +312 at ready, +176 at expiry, +224/228/232 at s0/s1/s2. s0 is negative.
  Armed bits 256 and 1024 seed +264 and +288 respectively. Result is the
  first action's return, fallback is b/e's return or 0 if skipped. Action
  is the committed letter, state the full packed word. Notice/error are
  +36/+40, signals are newly raised bits, ready/flag are +312/+308.
  Retry/timeout are +264/+288. retryAt is +248 if retry is armed, else 0.
  Seed active retry and timeout deadlines at now + 300000 and now + 180000.
C s0 s1 s2 s3 s4
  -> s0 s1 s2 s3 s4 signals
  Callback alone. Read the five stored words at tracker +224 through +240.
M mask due
  -> ready deferred
  Split an expired tracker timer using primary +112, without dispatching it.

Run with --game-root and --dependencies for an in-memory reference run.
Use --dump to print input and original output pairs separated by a tab.
Add --executable for comparison and optionally --report for a fresh JSON file.
Service data and XRPC are unavailable. Admission is a signed fixture at the
call site. No request generation, account input or client execution.
"""

import argparse
from collections import Counter
import itertools
import json
from pathlib import Path
import struct
import subprocess
import sys

from verify_ea3_bootstrap import map_pair


def signed(word):
    return word if word < 0x80000000 else word - 0x100000000


def response_attributes(game_root):
    """Read only in-memory XML fixtures through the original AVS and EA3 readers."""
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP

    u, avs, ea, _, _, arena, stack, end, _, _, _ = map_pair(game_root)
    source, offset = b'', 0
    read = end + 64
    document, size = 0x9000000, 0x100000
    u.mem_map(document, size)

    def reader(uc, address, length, data):
        nonlocal offset
        sp = uc.reg_read(UC_X86_REG_ESP)
        ret, _, target, count = struct.unpack('<4I', uc.mem_read(sp, 16))
        chunk = source[offset:offset + count]
        offset += len(chunk)
        if chunk:
            uc.mem_write(target, chunk)
        uc.reg_write(UC_X86_REG_EAX, len(chunk))
        uc.reg_write(UC_X86_REG_ESP, sp + 4)
        uc.reg_write(UC_X86_REG_EIP, ret)

    u.hook_add(UC_HOOK_CODE, reader, begin=read, end=read)

    def call(address, *args):
        sp = stack + 60000
        u.mem_write(sp, struct.pack('<I' + 'I'*len(args), end, *args))
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(address, end, count=1000000)
        assert u.reg_read(UC_X86_REG_EIP) == end
        return u.reg_read(UC_X86_REG_EAX)

    node_path, work, args = arena, arena + 64, arena + 256
    u.mem_write(node_path, b'pcbtracker\0')
    names = ('time', 'limit', 'ecenable', 'eclimit')
    samples = [None, '', '0', '1', '  120', '0020', '0x20', '-2', '+73', '9abc', 'foo',
               '4294967295', '4294967296', '99999999999999', '999999999999999',
               '9999999999999999', '99999999999999999', '9'*40]
    cases = [tuple(value if j == i else str(10+j) for j in range(4))
             for i, value in itertools.product(range(4), samples)]
    cases.extend(tuple(str(70+i) if bit else None for i, bit in enumerate(bits))
                 for bits in itertools.product((False, True), repeat=4))
    for values in cases:
        attrs = ''.join(f' {name}="{v}"' for name, v in zip(names, values) if v is not None)
        source = ('<?xml version="1.0" encoding="Shift-JIS"?><pcbtracker' + attrs + '/>').encode()
        offset = 0
        prop = call(avs + 0xB080, 0x1017, document, size)
        assert prop and call(avs + 0xB180, prop, 0, read, 0) < 0x80000000
        root = call(avs + 0xCC40, prop, 0, node_path)
        assert root
        u.mem_write(work, b'\xA5'*40)
        assert call(ea + 0x29C10, work, args) == 1
        assert not any(u.mem_read(work + 24, 16))
        assert call(ea + 0x29A00, work, root) == 1
        tokens = ['-' if v is None else v.encode().hex() or '_' for v in values]
        yield ('P', *tokens), struct.unpack('<4I', u.mem_read(work + 24, 16))


def reference(game_root):
    if not __debug__:
        raise RuntimeError('Assertions are required for the original image hashes and instruction checks')
    from unicorn import UC_HOOK_CODE
    from unicorn.x86_const import (
        UC_X86_REG_EAX,
        UC_X86_REG_EBP,
        UC_X86_REG_EDI,
        UC_X86_REG_EDX,
        UC_X86_REG_EIP,
        UC_X86_REG_ESP,
    )

    u, _, ea, hashes, exports, arena, stack, end, put, get, _ = map_pair(game_root)
    primary, tracker = arena, arena + 1024
    head, retry, timeout = primary + 120, tracker + 248, tracker + 272
    sp = stack + 60000
    signals, returns, commits, visited = [], [], [], []
    admission = now = 0
    commands, expected, counts = [], [], Counter()

    def record(group, inputs, outputs):
        commands.append(' '.join(map(str, inputs)))
        expected.append(' '.join(map(str, outputs)))
        counts[group] += 1

    # Only these instruction ranges, fixed import hooks and logging sites are reachable.
    allowed = (
        (0x98C0, 0x98CC),    # Option lookup
        (0xC7DD, 0xC81E),    # Expired timer, stop before event dispatch
        (0x25CE0, 0x25D09),  # Primary tracker notice
        (0x25F00, 0x26142),  # Machine dispatch, packing and setup
        (0x29760, 0x2981B),  # Timer remove and insert
        (0x2A990, 0x2ADD9),  # Admission, option, response handling and timers
        (0x2AE90, 0x2AFBF),  # Tracker window reschedule
        (0x2ADE0, 0x2AE82),  # Timer cancellation, refresh failure and timeout
        (0x2AFE0, 0x2AFFB),  # Tracker event route
        (0x2B030, 0x2B08C),  # Notice forwarding and callback
        (0x3BCD0, 0x3BD38),  # Unsigned clock division
        (0x3BD40, 0x3BD74),  # Millisecond multiplication
    )

    def hook(uc, address, size, unused):
        off = address - ea
        if off == 0x2A9CD:
            # Skip the CALL itself. Leave the caller's own stack cleanup intact.
            visited.append('admission')
            top = uc.reg_read(UC_X86_REG_ESP)
            assert get(top) == 0 and get(top + 8) == tracker + 184
            assert (get(top + 12), get(top + 16)) == (ea + 0x2B050, primary)
            uc.reg_write(UC_X86_REG_EAX, admission & 0xFFFFFFFF)
            uc.reg_write(UC_X86_REG_EIP, ea + 0x2A9D2)
        elif off in (0x2AF94, 0x2AFB1):
            # Skip the two diagnostic prints. The original caller cleans its stack.
            uc.reg_write(UC_X86_REG_EIP, address + 5)
        elif off == 0x2AA20:
            assert uc.reg_read(UC_X86_REG_EAX) == tracker and signed(get(tracker + 224)) <= 0
            visited.append('initial' if uc.reg_read(UC_X86_REG_EDX) else 'refresh')
        elif off == 0x2A9F0:
            visited.append('option')
        elif off == 0x2ADE0:
            visited.append('cancel')
        elif off == 0x2AE60:
            visited.append('timeout')
        elif off == 0x25F56:
            returns.append(signed(uc.reg_read(UC_X86_REG_EAX)))
        elif off == 0x25FA0:
            entry = get(tracker + 20) + uc.reg_read(UC_X86_REG_EBP)
            commits.append(chr(get(entry) & 255))
        elif off in (0x3B8D6, 0x3B8F4, 0x3B98A):
            return  # Import jumps for zero-fill, event signal and clock
        elif address in (exports[232], exports[26], exports[47]):
            top = uc.reg_read(UC_X86_REG_ESP)
            arg = get(top + 4)
            value = 0
            if address == exports[232]:
                assert (arg, get(top + 8), get(top + 12)) == (tracker + 48, 0, 128)
                uc.mem_write(arg, bytes(128))
            elif address == exports[26]:
                assert arg == get(primary + 108)
                signals.append(get(top + 8))
            else:
                assert arg == 0
                value = now & 0xFFFFFFFF
                uc.reg_write(UC_X86_REG_EDX, now >> 32)
            uc.reg_write(UC_X86_REG_EAX, value)
            uc.reg_write(UC_X86_REG_ESP, top + 4)
            uc.reg_write(UC_X86_REG_EIP, get(top))
        elif not any(lo <= off < hi for lo, hi in allowed):
            raise RuntimeError(f'Unexpected instruction at {address:08X}')

    u.hook_add(UC_HOOK_CODE, hook)

    def run(off, stop=end):
        u.reg_write(UC_X86_REG_ESP, sp)
        u.emu_start(ea + off, stop, count=5000)
        assert u.reg_read(UC_X86_REG_EIP) == stop, f'Instruction limit from {off:X}'

    def call(off, *args):
        u.mem_write(sp, struct.pack('<I' + 'I' * len(args), end, *(v & 0xFFFFFFFF for v in args)))
        run(off)
        assert u.reg_read(UC_X86_REG_ESP) == sp + 4
        return signed(u.reg_read(UC_X86_REG_EAX))

    # Use the original 3 x 6 program, actions and notice chain. No worker,
    # service table or transport owner is created in this synthetic primary.
    put(primary + 4, primary)
    put(primary + 108, 0xC002F)
    put(primary + 136, tracker)
    assert call(0x26080, tracker, ea + 0x54180, 6, 3, ea + 0x4D5E0, 13, ea + 0x2B030, primary) == 0
    put(tracker + 296, ea + 0x25CE0)
    initial = bytes(u.mem_read(tracker, 344))

    def reset(mask):
        signals.clear()
        commits.clear()
        returns.clear()
        visited.clear()
        put(primary + 112, mask)
        put(head, 0)
        u.mem_write(tracker, initial)

    def arm(timer, deadline, bits):
        u.mem_write(timer, struct.pack('<Q', deadline))
        put(timer + 16, bits)
        call(0x297A0, head, timer)

    groups = {
        (0, 6): ('initial_admission', 'admission'),
        (2, 8): ('refresh_admission', 'admission'),
        (1, 9): ('initial_failure', 'initial'),
        (2, 9): ('refresh_failure', 'refresh'),
        (2, 7): ('cancel', 'cancel'),
        (2, 10): ('timeout', 'timeout'),
    }

    def event(
        row, bit, mask, admit=-1, option=0, tick=1000, expiry=0, armed=0, ready=0, status=(-1, 0, 0)
    ):
        nonlocal admission, now
        admission, now = admit, tick
        group, first = groups[row, bit]
        assert status[0] < 0
        reset(mask)
        put(ea + 0x56190 + 3 * 4, option)
        before = (0x80000000, 0x80000001, 2)[row]
        put(tracker, before)
        put(tracker + 36, 2)
        u.mem_write(tracker + 176, struct.pack('<Q', expiry))
        u.mem_write(tracker + 224, struct.pack('<iII', *status))
        put(tracker + 312, ready)
        if armed & 256:
            arm(retry, now + 300000, 256)
        if armed & 1024:
            arm(timeout, now + 180000, 1024)
        call(0x2AFE0, primary, bit)
        assert get(tracker + 4) == before and len(commits) == 1
        assert returns and len(returns) == len(visited)
        assert visited == ([first, 'option'] if bit == 7 or returns[0] < 0 else [first])
        if len(returns) == 2:
            assert returns[1] == option
        assert signals in ([], [0x40000000])

        # Cross-check the timer flags against actual queue membership, including
        # removal behind a live timeout and reinsertion at an equal deadline.
        active = {timer for timer in (retry, timeout) if get(timer + 16)}
        timer = get(head)
        last = 0
        while timer:
            assert timer in active
            active.remove(timer)
            deadline = struct.unpack('<Q', u.mem_read(timer, 8))[0]
            assert deadline >= last
            last, timer = deadline, get(timer + 8)
        assert not active
        retry_at = struct.unpack('<Q', u.mem_read(retry, 8))[0] if get(retry + 16) else 0
        record(
            group,
            ('E', row, bit, mask, admit, option, tick, expiry, armed, ready, *status),
            (
                returns[0],
                returns[1] if len(returns) == 2 else 0,
                commits[0],
                get(tracker),
                get(tracker + 36),
                get(tracker + 40),
                get(primary + 112),
                sum(signals),
                get(tracker + 312),
                u.mem_read(tracker + 308, 1)[0],
                get(retry + 16),
                get(timeout + 16),
                retry_at,
            ),
        )

    for status in ((-1, 2, 3, 4, 5), (-11, 404, 0, 1, 17), (-18, 0, 128, 9, 60), (-7, 0, 0, 0, 0)):
        reset(0x240)
        u.mem_write(tracker + 224, b'\xFF' * 20)
        assert call(0x2B050, tracker + 184, *status, primary) == 0
        stored = struct.unpack('<iIIII', u.mem_read(tracker + 224, 20))
        assert signals == [512] and stored == status and get(primary + 112) == 0x240
        record('callback', ('C', *status), (*stored, signals[0]))

    # Different unrelated bits must survive both clearing and restoring 0xD80.
    masks = (0, 0x240, 0xD80, 0xFC0, 0x5A5A5A5A, 0xFFFFFFFF)
    arms = (0, 256, 1024, 1280)
    for (row, bit), mask, admit, opt in itertools.product(
        ((0, 6), (2, 8)), masks, (-2147483648, -1, 0, 1, 2147483647), (0, 1, 7)
    ):
        event(row, bit, mask, admit, opt, ready=int(row == 2))
    for mask, armed in itertools.product(masks, arms):
        event(2, 10, mask, armed=armed, ready=1)

    for mask, armed, option in itertools.product(masks, arms, (0, 1, 7)):
        event(2, 7, mask, option=option, armed=armed, ready=1)

    # Exercise both failure wrappers and the full 100..137 jump table with
    # ordinary out-of-range controls. Never supply a successful first word.
    failures = [(-1, 11, 22), (-11, 503, 121), (-7, 1, 128)]
    failures.extend((-18, 17, code) for code in (0, *range(99, 139), 500))
    for row, opt, status in itertools.product((1, 2), (0, 1), failures):
        event(row, 9, 0x240, option=opt, expiry=901000, armed=1280, ready=1, status=status)
    # Expired, equal, odd half-intervals, the three-minute floor and carries
    # across both halves of the clock. Code 128 also caps the retry interval.
    for tick, delta, armed, status in itertools.product(
        (1000, 0xFFFFFFF1, 0x100000021),
        (-1, 0, 1, 359999, 360000, 360001, 360002, 0x200000005),
        arms,
        ((-11, 17, 0), (-18, 0, 128), (-18, 0, 129)),
    ):
        event(2, 9, 0x5A5A5A5A, tick=tick, expiry=tick + delta, armed=armed, ready=1, status=status)

    def clock_case(op, row, tick, armed, fields):
        nonlocal now
        now = tick
        reset(0x240 if op == 'S' else 0xFC0)
        put(tracker, 0x80000001 if row == 1 else 2)
        put(tracker + 36, 2)
        put(tracker + 312, 1)
        u.mem_write(tracker + 308, b'\x01')
        if armed & 256:
            arm(retry, now + 300000, 256)
        if armed & 1024:
            arm(timeout, now + 180000, 1024)
        if op == 'S':
            lifetime, *words = fields
            u.mem_write(tracker + 208, struct.pack('<4I', *words))
            assert call(0x2B050, tracker + 184, 0, 0, 0, 0, lifetime, primary) == 0
            assert signals == [512]
            signals.clear()
            call(0x2AFE0, primary, 9)
            assert visited == ['initial' if row == 1 else 'refresh']
            assert commits == ['d' if row == 1 else 'k']
        else:
            u.mem_write(tracker + 328, struct.pack('<3I', *fields))
            call(0x2AFE0, primary, 11)
            assert commits == ['M']
        assert returns == [0]
        def wide(offset):
            return struct.unpack('<Q', u.mem_read(tracker + offset, 8))[0]
        active = {timer for timer in (retry, timeout) if get(timer + 16)}
        first = current = get(head)
        last = 0
        while current:
            assert current in active
            active.remove(current)
            deadline = wide(current - tracker)
            assert deadline >= last
            last, current = deadline, get(current + 8)
        assert not active
        record(
            {'d': 'initial_clock', 'k': 'renewal_clock', 'M': 'window'}[commits[0]],
            (op, *((row,) if op == 'S' else ()), tick, armed, *fields),
            (commits[0], get(tracker), get(tracker+36), get(primary+112), sum(signals),
             wide(176), get(retry+16), wide(248), get(timeout+16), wide(272),
             get(first+16) if first else 0, get(tracker+300), get(tracker+304),
             u.mem_read(tracker+308, 1)[0], get(tracker+312),
             get(tracker+320), get(tracker+324), get(tracker+328)),
        )

    for row, tick, armed, lifetime, seconds in itertools.product(
        (1, 2), (1000, 1999, 0x100000021, 0xFFFFFFF0 * 1000 + 999), arms,
        (0, 1, 359, 360, 361, 720, 0x7FFFFFFF, 0xFFFFFFFF),
        ((0, 0), (180, 0), (0, 60), (600, 720)),
    ):
        clock_case('S', row, tick, armed, (lifetime, 17, seconds[0], 23, seconds[1]))
    for start, span, armed, delta, previous in itertools.product(
        (5000, 0xFFFFF100), (60, 1800, 1802, 7200), arms, (-1, 0, 1), (60, 61),
    ):
        clock_case('W', 2, (start + delta) * 1000 + 999, armed,
                   (start - previous, start, (start + span) & 0xFFFFFFFF))

    # Start at the due-node branch of 1000C770. No wait or worker is entered.
    for mask, due in itertools.product((*masks, 256, 1024), (256, 1024, 1280, 0xD80)):
        reset(mask)
        arm(retry, 1000, due)
        put(sp + 4, head)
        put(sp + 12, 0xFFFFFFFF)
        u.reg_write(UC_X86_REG_EAX, retry)
        u.reg_write(UC_X86_REG_EDI, primary)
        run(0xC7DD, ea + 0xC848)
        assert get(head) == get(retry + 16) == 0
        assert signals == ([due & ~mask] if due & ~mask else [])
        assert get(sp + 12) == due & mask
        record('masked_timer', ('M', mask, due), (get(sp + 12), sum(signals)))
    for inputs, outputs in response_attributes(game_root):
        record('response_attributes', inputs, outputs)
    return commands, expected, counts, hashes


def compare(executable, commands, expected):
    actual = subprocess.check_output(
        [str(executable), '--batch'], input='\n'.join(commands) + '\n', text=True, timeout=120
    ).splitlines()
    if len(actual) != len(expected):
        raise AssertionError(f'Expected {len(expected)} tracker rows, received {len(actual)}')
    for i, (command, original, native) in enumerate(zip(commands, expected, actual), 1):
        if native != original:
            raise AssertionError(f'Tracker row {i} {command}\noriginal {original}\nnative   {native}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--game-root', type=Path, required=True)
    parser.add_argument('--dependencies', type=Path, required=True)
    parser.add_argument('--executable', type=Path)
    parser.add_argument('--report', type=Path)
    parser.add_argument('--dump', action='store_true')
    args = parser.parse_args()
    root = args.game_root.resolve()
    if args.report and (args.report.exists() or args.report.resolve().is_relative_to(root)):
        parser.error('Use a fresh report path outside the original files')
    if args.executable and args.executable.resolve().is_relative_to(root):
        parser.error('Use a native comparison CLI outside the original files')
    sys.path.insert(0, str(args.dependencies.resolve()))
    commands, expected, counts, hashes = reference(root)
    if args.dump:
        for command, original in zip(commands, expected):
            print(command, original, sep='\t')
    if args.executable:
        compare(args.executable.resolve(), commands, expected)
    status = 'passed' if args.executable else 'reference_only'
    if args.report:
        report = dict(
            status=status,
            dll_sha256=hashes,
            **counts,
            limits=(
                'Isolated tracker event actions, notices, callback words, error branches and due timers. '
                'Clock, signal delivery, memory fill and admission are fixtures. Service data and XRPC '
                'are unavailable. Callback clocks use fixture values. No request, worker or game execution.'
            ),
        )
        with args.report.open('x', encoding='utf8') as fp:
            json.dump(report, fp, indent=2)
            fp.write('\n')
    print('EA3 tracker', status, len(commands), dict(counts), file=sys.stderr if args.dump else sys.stdout)


if __name__ == '__main__':
    main()

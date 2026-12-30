"""Compare the age-20 combo voice and the next Just Reflec particle.

Both original updates share one seeded stream. Only the audio and display
receivers are replaced, leaving voice selection and particle draws in x86.
"""

from itertools import product
import random
import struct
import subprocess
import sys

from original_score_fixture import ROOT, call, end, note, put, scratch, u
from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (
    UC_X86_REG_EAX as AX, UC_X86_REG_ECX as CX, UC_X86_REG_EIP as IP,
    UC_X86_REG_ESP as SP, UC_X86_REG_FPCW as CW,
)


def cases():
    seeds = [
        (1008275, 1524355, 477317, 1609867),
        (12345, 67890, 112233, 445566),
        (0, 0, 0, 0),
        (0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 1),
    ]
    rng = random.Random(2019121100)
    seeds.extend(tuple(rng.getrandbits(32) for _ in range(4)) for _ in range(64))
    for words in seeds:
        for kind, announced, local in product(range(2), repeat=3):
            yield kind, announced, local, *words


def read(address):
    return int.from_bytes(u.mem_read(address, 4), "little")


def original(rows):
    combo, trail, particle, sprite, table = (scratch + i * 0x1000 for i in range(6, 11))
    stream = 0x10371FD0
    u.reg_write(CW, 0x027F)
    put(0x10A71F9C, scratch + 0xB000)
    put(note + 100, 128)
    put(note + 104, 1100)
    u.mem_write(note + 176, struct.pack("<ff", 0.0, -1.0))
    put(trail + 20, 1)
    put(trail + 112, sprite)
    put(trail + 116, sprite)
    put(trail + 120, table)
    put(trail + 148, particle)  # The first pool slot is always free.
    put(trail + 284, 1)  # Chart color
    put(trail + 288, note)
    put(trail + 296, 1)  # Following the note
    put(particle, 0x1028DD18)
    put(particle + 40, sprite)
    put(sprite, table)
    for slot, size in ((12, 0), (16, 4), (20, 4), (28, 8), (36, 8),
                       (80, 16), (88, 8), (104, 4)):
        pc = end + 0x400 + slot
        put(table + slot, pc)
        u.mem_write(pc, b"\xc2" + struct.pack("<H", size))

    voices, particles = [], []

    def receive(cpu, pc, size, context):
        sp = cpu.reg_read(SP)
        if pc == 0x100539B0:
            # The separate slot 132 cue is not the randomized voice.
            assert cpu.reg_read(AX) == 132 and read(sp + 4) == 0
            cpu.reg_write(AX, 1)
        elif pc == 0x1006BC80:
            assert read(sp + 4) == 50
            voices.append(cpu.reg_read(AX))
        else:
            assert cpu.reg_read(CX) == sprite
            particles.append((read(particle + 44), read(particle + 8), read(particle + 12)))
        cpu.reg_write(IP, read(sp))
        cpu.reg_write(SP, sp + (4 if pc == 0x1006BC80 else 8))

    hooks = [u.hook_add(UC_HOOK_CODE, receive, begin=pc, end=pc)
             for pc in (0x100539B0, 0x1006BC80, 0x1002AFE0)]
    try:
        for kind, announced, local, *words in rows:
            voices.clear()
            particles.clear()
            u.mem_write(combo, bytes(156))
            put(combo + 20, 1)
            u.mem_write(combo + 108, bytes((local, 1 - local)))
            put(combo + 132, 20)
            put(combo + 144, kind if local else -1)
            put(combo + 148, -1 if local else kind)
            put(combo + 152, announced)
            call(0x1015C720, ecx=particle)
            put(trail + 292, 1)  # Phase two emits on the upcoming update.

            u.mem_write(stream, struct.pack("<4I", *words))
            call(0x1014F140, ecx=combo)
            call(0x1015CCD0, ecx=trail)

            assert read(combo + 132) == 21 and len(voices) == int(local and not announced)
            assert read(trail + 292) == 0 and len(particles) == 1
            final = struct.unpack("<4I", u.mem_read(stream, 16))
            yield (voices[0] if voices else 0, *particles[0], *final)
    finally:
        for hook in hooks:
            u.hook_del(hook)


def verify():
    rows = list(cases())
    expected = list(original(rows))
    commands = "".join(" ".join(map(str, row)) + "\n" for row in rows)
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / ".build" / ("rboriginalprocesses" + suffix)
    lines = subprocess.check_output([exe, "--award-order"], input=commands, text=True).splitlines()
    if len(lines) != len(rows):
        raise AssertionError(f"Expected {len(rows)} award updates, got {len(lines)}")
    for row, want, line in zip(rows, expected, lines):
        actual = tuple(map(int, line.split()))
        if actual != want:
            raise AssertionError((row, want, actual))
    print(f"PASS {len(rows)} original combo voice and Just Reflec particle updates with shared RNG")


if __name__ == "__main__":
    verify()

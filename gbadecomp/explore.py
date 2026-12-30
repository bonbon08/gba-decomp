"""Findet Code: ab bekannten Einspruengen dem Programmfluss nach, dazu Sprungtabellen und Funktionszeiger."""
from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path

from .arm import flow_arm, flow_thumb

ROM = 0x08000000


class Memory:
    """Ein Stueck Speicher ab einer Adresse"""

    def __init__(self, base: int, data: bytes) -> None:
        self.base, self.data, self.end = base, data, base + len(data)
        self._half = memoryview(data[:len(data) & ~1]).cast("H")
        self._word = memoryview(data[:len(data) & ~3]).cast("I")

    def half(self, a: int) -> int:
        i = a - self.base
        return self._half[i >> 1] if 0 <= i < len(self.data) - 1 else 0

    def word(self, a: int) -> int:
        i = a - self.base
        return self._word[i >> 2] if 0 <= i < len(self.data) - 3 and not i & 3 else 0

    def has(self, a: int) -> bool:
        return self.base <= a < self.end - 3


@dataclass
class Found:
    """Gefundener Code. Schluessel ist die Adresse, Bit 0 bedeutet Thumb."""
    mem: Memory
    insns: dict[int, int] = field(default_factory=dict)     # -> Laenge
    leaders: set[int] = field(default_factory=set)          # Einspruenge und Sprungziele
    functions: set[int] = field(default_factory=set)
    literals: set[int] = field(default_factory=set)         # Adressen von Konstanten im Code


def step(mem: Memory, key: int) -> tuple[str, int, int]:
    if key & 1:
        a = key & ~1
        return flow_thumb(mem.half(a), mem.half(a + 2), a)
    return flow_arm(mem.word(key), key)


def _table(mem: Memory, jump: int, literals: list[int]) -> list[int]:
    """Ziele einer Sprungtabelle, wie sie Compiler vor 'mov pc, rX' oder 'ldr pc, [..]' erzeugen"""
    for lit in reversed(literals):
        at = mem.word(lit)
        if at & 3 or not mem.has(at) or not -0x400 < at - jump < 0x1000:
            continue
        out: list[int] = []
        while len(out) < 512 and mem.has(at + 4 * len(out)):
            to = mem.word(at + 4 * len(out))
            if to & 1 or not mem.has(to) or abs(to - jump) > 0x8000 or at <= to < at + 4 * len(out) + 4:
                break
            if out and at + 4 * len(out) >= min((t for t in out if t > at), default=1 << 32):
                break
            out.append(to)
        if out:
            return out
    return []


def follow(f: Found, starts: list[int], guess: bool = False, limit: int = 1 << 30, stop: set[int] = frozenset()) -> set[int] | None:
    """Nimmt alles auf, was von den Starts erreichbar ist, und liefert aufgerufene Funktionen.

    guess: die Starts sind nur vermutet. Dann wird nichts uebernommen, sobald etwas Ungueltiges auftaucht.
    stop: schon anderswo uebersetzte Einspruenge, dort endet die Suche."""
    mem, insns = f.mem, {} if guess else f.insns
    leaders, literals, calls = set(), set(), set()
    work = [s for s in starts if mem.has(s & ~1)]
    leaders.update(work)
    while work:
        key = work.pop()
        recent: list[int] = []                              # zuletzt geladene Konstanten in diesem Lauf
        regs: dict[int, int] = {}
        while key not in insns:
            if key in f.insns or (key in stop and key not in f.leaders):
                break
            t, a = key & 1, key & ~1
            kind, to, size = step(mem, key)
            if kind == "I" or a + size > mem.end:
                if guess:
                    return None
                break
            insns[key] = size
            if len(insns) > limit:
                return None
            after = key + size
            if t:
                op = mem.half(a)
                if op >> 11 == 9:
                    lit = (a + 4 & ~3) + (op & 255) * 4
                    literals.add(lit)
                    recent = recent[-5:] + [lit]
                    regs[op >> 8 & 7] = mem.word(lit)
            else:
                op = mem.word(a)
                if op & 0x0F7F0000 == 0x051F0000:
                    lit = a + 8 + (op & 0xFFF if op >> 23 & 1 else -(op & 0xFFF))
                    if not lit & 3:
                        literals.add(lit)
                        recent = recent[-5:] + [lit]
                        regs[op >> 12 & 15] = mem.word(lit)
                if op & 0xFFFF0F00 == 0xE28F0000:           # add rX, pc, #n: der uebliche Weg nach Thumb
                    regs[op >> 12 & 15] = a + 8 + (op & 255)
                if op == 0xE1A0E00F:                        # mov lr, pc: hierher kehrt der Aufruf zurueck
                    leaders.add(a + 8)
                    work.append(a + 8)
            if kind == "N":
                key = after
                continue
            if kind in "BC":
                leaders.add(to | t)
                if mem.has(to):
                    work.append(to | t)
                if kind == "B":
                    break
                if t:
                    key = after
                    continue
            elif kind in "LK":
                if mem.has(to):
                    calls.add(to | t)
                    if t and mem.half(to) & 0xFF87 == 0x4700:   # Aufruf ueber 'bx rN'
                        n = mem.half(to) >> 3 & 15
                        if n in regs and mem.has(regs[n] & ~1) and (regs[n] & 1 or not regs[n] & 3):
                            calls.add(regs[n])
                    regs.clear()
                leaders.add(after)
            elif kind == "S":
                leaders.add(after)
            elif kind in "XY":
                if t and op & 0xFF00 == 0x4600 or not t and op & 0x0C50F000 == 0x0410F000 or t and op & 0xFF87 == 0x4687:
                    for x in _table(mem, a, recent):
                        leaders.add(x | t)
                        work.append(x | t)
                if t and op & 0xFF87 == 0x4700 or not t and op & 0x0FFFFFF0 == 0x012FFF10:
                    n = op >> 3 & 15 if t else op & 15
                    if n in regs and mem.has(regs[n] & ~1) and (regs[n] & 1 or not regs[n] & 3):
                        calls.add(regs[n])
                if kind == "X":
                    break
                leaders.add(after)
            key = after
    if guess:
        f.insns.update(insns)
    f.leaders |= leaders
    f.literals |= literals
    return calls


def explore_rom(data: bytes, entries: set[int], log=lambda s: None) -> Found:
    mem = Memory(ROM, data)
    f = Found(mem)

    def take(starts: set[int]) -> None:
        while starts:
            f.functions |= starts
            starts = follow(f, sorted(starts)) - f.functions

    if data[3] == 0xEA:
        take({ROM})
    f.leaders |= entries
    calls = follow(f, sorted(entries))
    take(calls - f.functions)
    known = len(f.insns)
    # Zeiger auf Funktionen: ueberall, wenn das Ziel mit PUSH {.., lr} beginnt; aus Code heraus auch andere
    top = ROM + len(data)
    words = mem._word
    strong = {w for w in set(words) if w & 1 and ROM < w < top and mem.half(w - 1) >> 8 == 0xB5}
    tried: set[int] = set()

    def attempt(cands: set[int]) -> bool:
        any_new = False
        work = sorted(cands)
        while work:
            w = work.pop()
            if w in tried:
                continue
            tried.add(w)
            if w in f.functions:
                continue
            if w in f.insns:
                f.leaders.add(w)
                any_new = True
                continue
            calls = follow(f, [w], True, 6000)
            if calls is not None:
                f.functions.add(w)
                any_new = True
                work.extend(calls - tried)
        return any_new

    attempt(strong)
    while True:
        weak = set()
        for lit in f.literals:
            w = mem.word(lit)
            if w & 1 and ROM < w < top and w not in tried:
                before = mem.half(w - 3)
                if before & 0xFF87 == 0x4700 or before in (0, 0x46C0) or (w - 5) in f.literals:
                    weak.add(w)
        if not weak:
            break
        attempt(weak)
    log(f"{known} Befehle ab bekannten Einspruengen, {len(f.insns) - known} weitere ueber Zeiger gefunden")
    return f


def read_images(path: Path) -> list[tuple[int, Memory]]:
    data, out, pos = path.read_bytes(), [], 0
    while pos + 12 <= len(data):
        pc, base, size = struct.unpack_from("<III", data, pos)
        out.append((pc, Memory(base, data[pos + 12:pos + 12 + size])))
        pos += 12 + size
    return out


@dataclass
class Layer:
    """Eine Fassung des Arbeitsspeichers: Code, der gleichzeitig dort stehen kann"""
    code: dict[int, int] = field(default_factory=dict)      # Halbwort -> Inhalt
    insns: dict[int, int] = field(default_factory=dict)
    leaders: set[int] = field(default_factory=set)
    functions: set[int] = field(default_factory=set)

    def half(self, a: int) -> int:
        return self.code.get(a, 0)

    def word(self, a: int) -> int:
        return self.code.get(a, 0) | self.code.get(a + 2, 0) << 16


def explore_ram(images: list[tuple[int, Memory]]) -> list[Layer]:
    layers: list[Layer] = []
    done: set[tuple] = set()
    for pc, mem in images:
        f = Found(mem)
        starts = {pc}
        while starts:
            f.functions |= starts
            starts = (follow(f, sorted(starts)) or set()) - f.functions
        code = {a: mem.half(a) for k, n in f.insns.items() for a in range(k & ~1, (k & ~1) + n, 2)}
        sign = (pc, hash(tuple(sorted(code.items()))))
        if sign in done:
            continue
        done.add(sign)
        for lay in layers:
            if all(lay.code.get(a, v) == v for a, v in code.items()) and not any(k ^ 1 in lay.insns for k in f.insns):
                break
        else:
            lay = Layer()
            layers.append(lay)
        lay.code.update(code)
        lay.insns.update(f.insns)
        lay.leaders |= f.leaders
        lay.functions |= f.functions
    return layers

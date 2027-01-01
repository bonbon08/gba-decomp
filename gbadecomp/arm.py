"""ARM7TDMI: Programmfluss, Text und C je Befehl.

Jeder Befehl wird zu C, das dieselben Werte und dieselben Takte ergibt wie der Interpreter in runtime/cpu.c. Seltenes
(Betriebsarten, Mehrfachtransfer mit Sonderfaellen) ruft den Interpreter fuer genau diesen Befehl auf.
"""
from __future__ import annotations

from dataclasses import dataclass, field

CONDS = ("EQ", "NE", "CS", "CC", "MI", "PL", "VS", "VC", "HI", "LS", "GE", "LT", "GT", "LE", "", "NV")
# Z steht fuer N und Z zusammen, beide entstehen immer aus demselben Ergebnis
COND_USES = ("Z", "Z", "C", "C", "Z", "Z", "V", "V", "CZ", "CZ", "ZV", "ZV", "ZV", "ZV", "", "")
ALL = frozenset("ZCV")
REG = [f"r{i}" for i in range(13)] + ["sp", "lr", "pc"]
SHIFT = ("lsl", "lsr", "asr", "ror")

# Programmfluss: N weiter, B Sprung, C bedingter Sprung, L Aufruf, X Ziel erst zur Laufzeit, Y dasselbe bedingt, S BIOS-Aufruf, I ungueltig
Flow = tuple[str, int, int]     # Art, Ziel oder -1, Laenge


def sx(v: int, bits: int) -> int:
    return v - (1 << bits) if v >> (bits - 1) & 1 else v


def flow_thumb(op: int, after: int, pc: int) -> Flow:
    top = op >> 12
    if top == 0xD:
        cond = op >> 8 & 15
        if cond == 15:
            return "S", op & 255, 2
        if cond == 14:
            return "I", -1, 2
        return "C", pc + 4 + sx(op & 255, 8) * 2 & 0xFFFFFFFF, 2
    if top == 0xE:
        return ("I", -1, 2) if op & 0x800 else ("B", pc + 4 + sx(op & 0x7FF, 11) * 2 & 0xFFFFFFFF, 2)
    if top == 0xF:
        if op & 0x800:
            return "X", -1, 2
        if after >> 11 == 31:
            return "L", pc + 4 + (sx(op & 0x7FF, 11) << 12) + (after & 0x7FF) * 2 & 0xFFFFFFFF, 4
        return "N", -1, 2
    if top == 4 and op & 0xC00 == 0x400:
        kind = op >> 8 & 3
        if kind == 3:
            return ("I", -1, 2) if op & 0x87 else ("X", -1, 2)
        if kind != 1 and op & 0x87 == 0x87:
            return "X", -1, 2
        return "N", -1, 2
    if top == 0xB:
        if op & 0xF00 == 0 or (op & 0xF600 == 0xB400 and op & 0x1FF):
            return ("X" if op & 0xF00 == 0xD00 else "N"), -1, 2
        return "I", -1, 2
    if top == 0xC and not op & 255:
        return "I", -1, 2
    return "N", -1, 2


def flow_arm(op: int, pc: int) -> Flow:
    cond, kind = op >> 28, op >> 25 & 7
    if cond == 15:
        return "I", -1, 4
    end = "X" if cond == 14 else "Y"
    if kind == 5:
        to = pc + 8 + sx(op & 0xFFFFFF, 24) * 4 & 0xFFFFFFFF
        if op >> 24 & 1:
            return ("L" if cond == 14 else "K"), to, 4          # K: bedingter Aufruf
        return ("B" if cond == 14 else "C"), to, 4
    if kind == 7:
        return ("S", op >> 16 & 255, 4) if op >> 24 & 1 else ("I", -1, 4)
    if kind == 6 or (kind == 3 and op >> 4 & 1):
        return "I", -1, 4
    if kind == 4:
        return (end if op >> 20 & 1 and op >> 15 & 1 else "N"), -1, 4
    if op & 0x0FFFFFF0 == 0x012FFF10:
        return end, -1, 4
    if kind == 0 and op & 0x90 == 0x90:
        if not op >> 5 & 3:
            swap = op & 0x0FB00FF0 == 0x01000090
            return ("N" if op & 0x0FC000F0 == 0x90 or op & 0x0F8000F0 == 0x00800090 or swap else "I"), -1, 4
        if not op >> 20 & 1 and op >> 5 & 3 != 1:
            return "I", -1, 4
        return (end if op >> 20 & 1 and op >> 12 & 15 == 15 else "N"), -1, 4
    if kind in (0, 1):
        if op & 0x01900000 == 0x01000000:                       # MRS, MSR
            ok = op & 0x0FBF0FFF == 0x010F0000 or op & 0x0DB0F000 == 0x0120F000
            return ("N" if ok else "I"), -1, 4
        if kind == 0 and op & 0x10 and 15 in (op >> 8 & 15, op & 15):   # Schub um oder von pc ueber Register: gibt es in echtem Code nicht
            return "I", -1, 4
        return (end if op >> 12 & 15 == 15 and op >> 23 & 3 != 2 else "N"), -1, 4
    return (end if op >> 20 & 1 and op >> 12 & 15 == 15 else "N"), -1, 4


def waits(ops: list[int], t: int) -> bool:
    """Schleifenrumpf ohne den Ruecksprung: liest er nur, und rechnet jede Runde dasselbe wie die vorige?"""
    steps: list[tuple[set[int], set[int]]] = []             # gelesene, geschriebene Register
    for op in ops:
        if t:
            top, d, s, b = op >> 11, op & 7, op >> 3 & 7, op >> 8 & 7
            if top < 3:
                use, put = {s}, {d}
            elif top == 3:
                use, put = {s} if op >> 10 & 1 else {s, op >> 6 & 7}, {d}
            elif top == 4:
                use, put = set(), {b}
            elif top < 8:
                use, put = {b}, set() if top == 5 else {b}
            elif top == 8 and op >> 10 & 1:
                hd, hs, k = d | op >> 4 & 8, op >> 3 & 15, op >> 8 & 3
                if k == 3 or 15 in (hd, hs):
                    return False
                use, put = {hs} if k == 2 else {hd, hs}, set() if k == 1 else {hd}
            elif top == 8:
                k = op >> 6 & 15
                if k in (2, 3, 4, 5, 6, 7):                     # haengt am alten Uebertrag
                    return False
                use, put = {s} if k in (9, 15) else {d, s}, set() if k in (8, 10, 11) else {d}
            elif top == 9:
                use, put = set(), {b}
            elif top in (10, 11) and op >> 9 & 7 >= 3:
                use, put = {s, op >> 6 & 7}, {d}
            elif top in (13, 15, 17):
                use, put = {s}, {d}
            elif top == 19:
                use, put = {13}, {b}
            else:
                return False
        else:
            g, n, d = op >> 25 & 7, op >> 16 & 15, op >> 12 & 15
            if op >> 28 != 14:
                return False
            if g == 2 and op >> 20 & 1 and op >> 24 & 1 and not op >> 21 & 1:
                use, put = {n} - {15}, {d}
            elif g == 0 and op & 0x90 == 0x90 and op >> 5 & 3 and op >> 20 & 1 and op >> 24 & 1 and op >> 22 & 1 and not op >> 21 & 1:
                use, put = {n} - {15}, {d}
            elif (g == 1 or (g == 0 and not op & 0xFF0)) and op & 0x01900000 != 0x01000000 and op >> 21 & 15 not in (5, 6, 7):
                k = op >> 21 & 15
                use, put = (set() if k in (13, 15) else {n}) | (set() if g else {op & 15}), set() if 8 <= k < 12 else {d}
                if 15 in use:
                    return False
            else:
                return False
            if 15 in put:
                return False
        steps.append((use, put))
    changed = set().union(*(p for _, p in steps)) if steps else set()
    fresh: set[int] = set()
    for use, put in steps:
        if use & changed - fresh:                               # nimmt etwas aus der vorigen Runde mit
            return False
        fresh |= put
    return True


def reglist(bits: int) -> str:
    out, i = [], 0
    while i < 16:
        if bits >> i & 1:
            j = i
            while j < 12 and bits >> (j + 1) & 1:
                j += 1
            out.append(REG[i] if i == j else f"{REG[i]}-{REG[j]}")
            i = j
        i += 1
    return "{" + ", ".join(out) + "}"


def text_thumb(op: int, after: int, pc: int, word=None) -> str:
    d, s, n, b = op & 7, op >> 3 & 7, op >> 6 & 31, op >> 8 & 7
    top = op >> 11
    if top < 3:
        return f"{SHIFT[top]}s r{d}, r{s}, #{n or (0 if not top else 32)}" if top or n else f"movs r{d}, r{s}"
    if top == 3:
        x = op >> 6 & 7
        return f"{'subs' if op >> 9 & 1 else 'adds'} r{d}, r{s}, {'#' if op >> 10 & 1 else 'r'}{x}"
    if top < 8:
        return f"{('movs', 'cmp', 'adds', 'subs')[top - 4]} r{b}, #{op & 255:#x}"
    if top == 8:
        if op >> 10 & 1:
            hd, hs = REG[d | op >> 4 & 8], REG[op >> 3 & 15]
            k = op >> 8 & 3
            return f"bx {hs}" if k == 3 else f"{('add', 'cmp', 'mov')[k]} {hd}, {hs}"
        return f"{('ands', 'eors', 'lsls', 'lsrs', 'asrs', 'adcs', 'sbcs', 'rors', 'tst', 'negs', 'cmp', 'cmn', 'orrs', 'muls', 'bics', 'mvns')[op >> 6 & 15]} r{d}, r{s}"
    if top == 9:
        a = (pc + 4 & ~3) + (op & 255) * 4
        return f"ldr r{b}, =0x{word(a):08x}" if word else f"ldr r{b}, [0x{a:08x}]"
    if top < 12:
        return f"{('str', 'strh', 'strb', 'ldrsb', 'ldr', 'ldrh', 'ldrb', 'ldrsh')[op >> 9 & 7]} r{d}, [r{s}, r{op >> 6 & 7}]"
    if top < 18:
        name, k = (("str", 4), ("ldr", 4), ("strb", 1), ("ldrb", 1), ("strh", 2), ("ldrh", 2))[top - 12]
        return f"{name} r{d}, [r{s}, #{n * k:#x}]"
    if top < 20:
        return f"{'ldr' if top & 1 else 'str'} r{b}, [sp, #{(op & 255) * 4:#x}]"
    if top == 20:
        return f"adr r{b}, 0x{(pc + 4 & ~3) + (op & 255) * 4:08x}"
    if top == 21:
        return f"add r{b}, sp, #{(op & 255) * 4:#x}"
    if top < 24:
        if op & 0xF00 == 0:
            return f"{'sub' if op & 128 else 'add'} sp, #{(op & 127) * 4:#x}"
        if op & 0xE00 == 0x400:
            return "push " + reglist(op & 255 | (op & 256) << 6)
        if op & 0xE00 == 0xC00:
            return "pop " + reglist(op & 255 | (op & 256) << 7)
    if 24 <= top < 26:
        return f"{'ldmia' if top & 1 else 'stmia'} r{b}!, {reglist(op & 255)}"
    kind, to, size = flow_thumb(op, after, pc)
    if kind == "C":
        return f"b{CONDS[op >> 8 & 15].lower()} 0x{to:08x}"
    if kind == "S":
        return f"swi {to:#x}"
    if kind == "B":
        return f"b 0x{to:08x}"
    if kind == "L":
        return f"bl 0x{to:08x}"
    return f".hword {op:#06x}"


ALU = ("and", "eor", "sub", "rsb", "add", "adc", "sbc", "rsc", "tst", "teq", "cmp", "cmn", "orr", "mov", "bic", "mvn")


def _operand(op: int) -> str:
    if op >> 25 & 1 and op >> 26 & 3 == 0:
        r = op >> 7 & 30
        v = op & 255
        return f"#{(v >> r | v << 32 - r) & 0xFFFFFFFF if r else v:#x}"
    m, k, n = REG[op & 15], op >> 5 & 3, op >> 7 & 31
    if op >> 4 & 1:
        return f"{m}, {SHIFT[k]} {REG[op >> 8 & 15]}"
    if not n:
        return m if k == 0 else f"{m}, rrx" if k == 3 else f"{m}, {SHIFT[k]} #32"
    return f"{m}, {SHIFT[k]} #{n}"


def text_arm(op: int, pc: int, word=None) -> str:
    kind, to, _ = flow_arm(op, pc)
    cc = CONDS[op >> 28].lower()
    n, d = REG[op >> 16 & 15], REG[op >> 12 & 15]
    if kind == "I":
        return f".word {op:#010x}"
    if kind in "BC" and op >> 25 & 7 == 5:
        return f"b{cc} 0x{to:08x}"
    if kind in "LK":
        return f"bl{cc} 0x{to:08x}"
    if kind == "S":
        return f"swi{cc} {to:#x}"
    if op & 0x0FFFFFF0 == 0x012FFF10:
        return f"bx{cc} {REG[op & 15]}"
    g = op >> 25 & 7
    if g == 4:
        mode = ("da", "ia", "db", "ib")[op >> 23 & 3]
        return f"{'ldm' if op >> 20 & 1 else 'stm'}{mode}{cc} {n}{'!' if op >> 21 & 1 else ''}, {reglist(op & 0xFFFF)}{'^' if op >> 22 & 1 else ''}"
    if g in (2, 3) or (g == 0 and op & 0x90 == 0x90 and op >> 5 & 3):
        sign = "" if op >> 23 & 1 else "-"
        if g in (2, 3):
            name = ("ldr" if op >> 20 & 1 else "str") + ("b" if op >> 22 & 1 else "")
            off = _operand(op & ~(1 << 25)) if g == 3 else op & 0xFFF
        else:
            name = ("ldr" if op >> 20 & 1 else "str") + ("", "h", "sb", "sh")[op >> 5 & 3]
            off = op >> 4 & 0xF0 | op & 15 if op >> 22 & 1 else REG[op & 15]
        if isinstance(off, int):
            if n == "pc" and op >> 24 & 1 and op >> 20 & 1:
                a = pc + 8 + (off if not sign else -off)
                return f"{name}{cc} {d}, =0x{word(a & ~3):08x}" if word and name == "ldr" else f"{name}{cc} {d}, [0x{a:08x}]"
            if not off:
                return f"{name}{cc} {d}, [{n}]"
            off = f"#{sign}{off:#x}"
        else:
            off = sign + off
        return f"{name}{cc} {d}, [{n}, {off}]{'!' if op >> 21 & 1 else ''}" if op >> 24 & 1 else f"{name}{cc} {d}, [{n}], {off}"
    if g == 0 and op & 0x90 == 0x90:
        m, s = REG[op & 15], REG[op >> 8 & 15]
        f = "s" if op >> 20 & 1 else ""
        if op >> 24 & 1:
            return f"swp{'b' if op >> 22 & 1 else ''}{cc} {d}, {m}, [{n}]"
        if op >> 23 & 1:
            return f"{'s' if op >> 22 & 1 else 'u'}{'mlal' if op >> 21 & 1 else 'mull'}{f}{cc} {d}, {n}, {m}, {s}"
        return f"mla{f}{cc} {n}, {m}, {s}, {d}" if op >> 21 & 1 else f"mul{f}{cc} {n}, {m}, {s}"
    if op & 0x01900000 == 0x01000000:
        psr = "spsr" if op >> 22 & 1 else "cpsr"
        return f"msr{cc} {psr}, {_operand(op)}" if op >> 21 & 1 else f"mrs{cc} {d}, {psr}"
    code, f = op >> 21 & 15, "s" if op >> 20 & 1 else ""
    if 8 <= code < 12:
        return f"{ALU[code]}{cc} {n}, {_operand(op)}"
    if code in (13, 15):
        return f"{ALU[code]}{f}{cc} {d}, {_operand(op)}"
    return f"{ALU[code]}{f}{cc} {d}, {n}, {_operand(op)}"


@dataclass
class Code:
    """C eines Befehls; die Fassung haengt davon ab, welche Flags danach noch gebraucht werden"""
    forms: dict[str, str] = field(default_factory=dict)     # benoetigte Flags -> C; "" ist immer dabei
    sets: str = ""
    uses: str = ""
    bus: bool = False                                       # beruehrt den Speicher: Takte vorher abrechnen

    def c(self, live: frozenset) -> str:
        need = "".join(f for f in "ZCV" if f in live and f in self.sets)
        if need in self.forms:
            return self.forms[need]
        return next(v for k, v in sorted(self.forms.items(), key=lambda x: len(x[0])) if set(need) <= set(k))


def _logic(dest: str, x: str, carry: str | None = None) -> Code:
    """dest = x mit N und Z; carry: dasselbe mit Uebertrag aus dem Schieber"""
    def put(e: str) -> str:
        return f"{dest} = {e};"
    if carry is None:
        return Code({"": put(x), "Z": put(f"nz(c, {x})")}, "Z")
    return Code({"": put(x), "Z": put(f"nz(c, {x})"), "C": put(carry), "ZC": put(f"nz(c, {carry})")}, "ZC")


def _arith(dest: str, f: str, a: str, b: str, plain: str) -> Code:
    """f: adds, subs, adcs oder sbcs; dest leer: nur Flags"""
    put = f"{dest} = " if dest else ""
    return Code({"": f"{put}{plain};" if dest else "", "Z": f"{put}nz(c, {plain});", "ZCV": f"{put}{f}(c, {a}, {b});"}, "ZCV", "C" if f in ("adcs", "sbcs") else "")


def _plain(text: str, bus: bool = False, uses: str = "") -> Code:
    return Code({"": text}, "", uses, bus)


def _mem(base: str, off: int) -> str:
    return f"{base} + {off:#x}" if off else base


LOADS = {"ldr": "ld32", "ldrh": "ld16", "ldrb": "ld8", "ldrsh": "lds16", "ldrsb": "lds8"}


def emit_thumb(op: int, after: int, pc: int, literal=None) -> Code:
    """Befehle ohne Sprung; literal(Adresse) liefert Konstanten aus dem Modul oder None"""
    d, s, n, b = f"r{op & 7}", f"r{op >> 3 & 7}", op >> 6 & 31, f"r{op >> 8 & 7}"
    top = op >> 11
    if top < 3:
        if not top and not n:
            return _logic(d, s)
        n = n or 32
        x = f"{s} << {n}" if not top else ("0" if n == 32 else f"{s} >> {n}") if top == 1 else f"(u32)((i32){s} >> {min(n, 31)})"
        return _logic(d, x, f"{SHIFT[top]}s(c, {s}, {n})")
    if top == 3:
        y = str(op >> 6 & 7) if op >> 10 & 1 else f"r{op >> 6 & 7}"
        return _arith(d, "subs", s, y, f"{s} - {y}") if op >> 9 & 1 else _arith(d, "adds", s, y, f"{s} + {y}" if y != "0" else s)
    if top < 8:
        k = f"{op & 255:#x}" if op & 255 > 9 else str(op & 255)
        if top == 4:
            return _logic(b, k)
        return _arith("" if top == 5 else b, "adds" if top == 6 else "subs", b, k, f"{b} {'+' if top == 6 else '-'} {k}")
    if top == 8:
        if op >> 10 & 1:
            hd, hs = REG[op & 7 | op >> 4 & 8], op >> 3 & 15
            y = f"{pc + 4:#x}" if hs == 15 else REG[hs]
            k = op >> 8 & 3
            if k == 1:
                return _arith("", "subs", hd if hd != "pc" else f"{pc + 4:#x}", y, f"{hd} - {y}")
            return _plain(f"{hd} {'+=' if k == 0 else '='} {y};")
        k = op >> 6 & 15
        if k in (0, 1, 12, 14):
            return _logic(d, f"{d} {('&', '^', '|', '& ~')[(0, 1, 12, 14).index(k)]}{'' if k == 14 else ' '}{s}")
        if k in (2, 3, 4, 7):
            f = SHIFT[(2, 3, 4, 7).index(k)]
            e = _logic(d, f"{f}({d}, {s})", f"{f}s(c, {d}, {s})")
            return Code({a: f"WAIT(1); {t}" for a, t in e.forms.items()}, e.sets, "C")
        if k == 5:
            return _arith(d, "adcs", d, s, f"{d} + {s} + c->cf")
        if k == 6:
            return _arith(d, "sbcs", d, s, f"{d} - {s} - !c->cf")
        if k == 8:
            return Code({"": "", "Z": f"nz(c, {d} & {s});"}, "Z")
        if k == 9:
            return _arith(d, "subs", "0", s, f"0 - {s}")
        if k == 10:
            return _arith("", "subs", d, s, f"{d} - {s}")
        if k == 11:
            return _arith("", "adds", d, s, f"{d} + {s}")
        if k == 13:
            e = _logic(d, f"{d} * {s}")
            return Code({a: f"WAIT(mul_time({d})); {t}" for a, t in e.forms.items()}, "Z")
        return _logic(d, f"~{s}")
    if top == 9:
        a = (pc + 4 & ~3) + (op & 255) * 4
        v = literal(a) if literal else None
        return _plain(f"{b} = LIT({v:#x});") if v is not None else _plain(f"{b} = ld32(c, {a:#x});", True)
    if top < 12:
        a = f"{s} + r{op >> 6 & 7}"
        k = op >> 9 & 7
        if k < 3:
            return _plain(f"{('st32', 'st16', 'st8')[k]}(c, {a}, {d});", True)
        return _plain(f"{d} = {('lds8', 'ld32', 'ld16', 'ld8', 'lds16')[k - 3]}(c, {a});", True)
    if top < 18:
        f, k = (("st32", 4), ("ld32", 4), ("st8", 1), ("ld8", 1), ("st16", 2), ("ld16", 2))[top - 12]
        a = _mem(s, n * k)
        return _plain(f"{d} = {f}(c, {a});" if top & 1 else f"{f}(c, {a}, {d});", True)
    if top < 20:
        a = _mem("sp", (op & 255) * 4)
        return _plain(f"{b} = ld32(c, {a});" if top & 1 else f"st32(c, {a}, {b});", True)
    if top == 20:
        return _plain(f"{b} = {(pc + 4 & ~3) + (op & 255) * 4:#x};")
    if top == 21:
        return _plain(f"{b} = {_mem('sp', (op & 255) * 4)};")
    if top < 24:
        if op & 0xF00 == 0:
            return _plain(f"sp {'-=' if op & 128 else '+='} {(op & 127) * 4:#x};")
        load = op >> 11 & 1
        bits = op & 255 | (0 if load else (op & 256) << 6)
        size = 4 * bits.bit_count()
        return _plain(f"sp += {size:#x}; ldm(c, sp - {size:#x}, {bits:#x});" if load else f"sp -= {size:#x}; stm(c, sp, {bits:#x});", True)
    if top < 26:
        r, bits = op >> 8 & 7, op & 255
        size = 4 * bits.bit_count()
        if top & 1:
            return _plain(f"{b} += {size:#x}; ldm(c, {b} - {size:#x}, {bits:#x});", True)
        if bits >> r & 1 and bits & (1 << r) - 1:
            return _plain(f"{b} += {size:#x}; stm(c, {b} - {size:#x}, {bits:#x});", True)
        return _plain(f"stm(c, {b}, {bits:#x}); {b} += {size:#x};", True)
    if top == 30:
        return _plain(f"lr = {pc + 4 + (sx(op & 0x7FF, 11) << 12) & 0xFFFFFFFF:#x};")
    raise ValueError(f"{op:04x}")


def _shifted(op: int, pc: int) -> tuple[str, str | None, bool]:
    """Zweiter Operand: Ausdruck, Ausdruck mit Uebertrag, Takt fuer Registerschub"""
    if op >> 25 & 1:
        r, v = op >> 7 & 30, op & 255
        v = (v >> r | v << 32 - r) & 0xFFFFFFFF if r else v
        return f"{v:#x}", f"(c->cf = {v >> 31}, {v:#x}u)" if r else None, False
    k, n, m = op >> 5 & 3, op >> 7 & 31, op & 15
    if op >> 4 & 1:
        x, by = f"{pc + 12:#x}" if m == 15 else REG[m], REG[op >> 8 & 15]
        return f"{SHIFT[k]}({x}, {by})", f"{SHIFT[k]}s(c, {x}, {by})", True
    x = f"{pc + 8:#x}" if m == 15 else REG[m]
    if not n:
        if k == 0:
            return x, None, False
        if k == 3:
            return f"rrx(c, {x})", f"rrxs(c, {x})", False
        n = 32
    plain = (f"({x} << {n})", "0" if n == 32 else f"({x} >> {n})", f"(u32)((i32){x} >> {min(n, 31)})", f"ror({x}, {n})")[k]
    return plain, f"{SHIFT[k]}s(c, {x}, {n})", False


def emit_arm(op: int, pc: int, literal=None) -> Code | None:
    """None: der Interpreter uebernimmt diesen Befehl. Die Bedingung steht noch nicht im Ergebnis."""
    g = op >> 25 & 7
    n, d = op >> 16 & 15, op >> 12 & 15
    if g == 0 and op & 0x90 == 0x90:
        k = op >> 5 & 3
        if not k:
            if op >> 23 & 3:                                    # SWP, lange Multiplikation
                return None
            m, s, x = REG[op & 15], REG[op >> 8 & 15], op >> 21 & 1
            if 15 in (n, op & 15, op >> 8 & 15) or (x and d == 15):
                return None
            t = f"WAIT({'1 + ' if x else ''}mul_time({s})); "
            e = f"{m} * {s}" + (f" + {REG[d]}" if x else "")
            return Code({"": f"{t}{REG[n]} = {e};", "Z": f"{t}{REG[n]} = nz(c, {e});"}, "Z") if op >> 20 & 1 else _plain(f"{t}{REG[n]} = {e};")
        if not op >> 22 & 1 and op & 15 == 15:
            return None
        off = f"{op >> 4 & 0xF0 | op & 15:#x}" if op >> 22 & 1 else REG[op & 15]
        name = ("ldr" if op >> 20 & 1 else "str") + ("", "h", "sb", "sh")[k]
        return _transfer(op, pc, off, name, literal)
    if g in (0, 1):
        if op & 0x01900000 == 0x01000000 or d == 15 and op >> 23 & 3 != 2:
            return None
        if g == 0 and op & 0x10 and 15 in (op >> 8 & 15, op & 15):
            return None
        code, s = op >> 21 & 15, op >> 20 & 1
        y, yc, slow = _shifted(op, pc)
        a = f"{pc + (12 if slow else 8):#x}" if n == 15 else REG[n]
        dest = "" if 8 <= code < 12 else REG[d]
        logic = {0: "&", 1: "^", 8: "&", 9: "^", 12: "|", 13: "", 14: "& ~", 15: "~"}
        if code in logic:
            def join(v: str) -> str:
                sign = logic[code]
                return f"{a} {sign}{'' if '~' in sign else ' '}{v}" if code not in (13, 15) else f"{sign}{v}"
            if not s:
                e = _plain(f"{dest} = {join(y)};")
            elif dest:
                e = _logic(dest, join(y), join(yc) if yc else None)
            else:
                e = Code({"": "", "Z": f"nz(c, {join(y)});"} | ({"C": f"(void)({join(yc)});", "ZC": f"nz(c, {join(yc)});"} if yc else {}), "ZC" if yc else "Z")
        else:
            p, q, f = {2: (a, y, "subs"), 3: (y, a, "subs"), 4: (a, y, "adds"), 5: (a, y, "adcs"), 6: (a, y, "sbcs"), 7: (y, a, "sbcs"),
                       10: (a, y, "subs"), 11: (a, y, "adds")}[code]
            plain = f"{p} {'+' if f in ('adds', 'adcs') else '-'} {q}" + {"adcs": " + c->cf", "sbcs": " - !c->cf"}.get(f, "")
            e = _arith(dest, f, p, q, plain)
            if not s:
                e = Code({"": e.forms[""]}, "", e.uses)
        uses = "C" if "rrx" in y or slow else ""
        wait = "WAIT(1); " if slow else ""
        return Code({k: wait + v for k, v in e.forms.items()}, e.sets, e.uses + uses)
    if g in (2, 3):
        off = _shifted(op & ~(1 << 25), pc)[0] if g == 3 else f"{op & 0xFFF:#x}"
        e = _transfer(op, pc, off, ("ldr" if op >> 20 & 1 else "str") + ("b" if op >> 22 & 1 else ""), literal)
        if e and "rrx" in off:
            e.uses = "C"
        return e
    if g == 4:
        bits, load, back = op & 0xFFFF, op >> 20 & 1, op >> 21 & 1
        if op >> 22 & 1 or not bits or bits >> 15 or n == 15 or (back and bits >> n & 1):
            return None
        size, up, pre, r = 4 * bits.bit_count(), op >> 23 & 1, op >> 24 & 1, REG[n]
        at = (4 if pre else 0) if up else -size + (0 if pre else 4)
        a = f"{r} {'-' if at < 0 else '+'} {abs(at):#x}" if at else r
        move = f" {r} {'+=' if up else '-='} {size:#x};" if back else ""
        if bits >> n & 1 and load:
            move = ""
        return _plain(f"{'ldm' if load else 'stm'}(c, {a}, {bits:#x});{move}", True)
    return None


def _transfer(op: int, pc: int, off: str, name: str, literal) -> Code | None:
    n, d, load = op >> 16 & 15, op >> 12 & 15, op >> 20 & 1
    pre, sign = op >> 24 & 1, "+" if op >> 23 & 1 else "-"
    back = not pre or op >> 21 & 1
    if d == 15 or (n == 15 and back):
        return None
    f = LOADS[name] if load else {"str": "st32", "strb": "st8", "strh": "st16"}[name]
    if n == 15:
        if not off.startswith("0x"):
            return None
        a = pc + 8 + (int(off, 16) if sign == "+" else -int(off, 16))
        v = literal(a) if literal and name == "ldr" and not a & 3 else None
        if v is not None:
            return _plain(f"{REG[d]} = LIT({v:#x});")
        at = f"{a:#x}"
    else:
        at = REG[n] if not pre or off == "0x0" else f"{REG[n]} {sign} {off}"
    if not back:
        return _plain(f"{REG[d]} = {f}(c, {at});" if load else f"{f}(c, {at}, {REG[d]});", True)
    to = f"{REG[n]} {sign} {off}"
    if load:
        body = f"u32 a = {REG[n]}; {REG[n]} = {to}; {REG[d]} = {f}(c, {'a' if not pre else REG[n]});"
        if n == d:
            body = f"{REG[d]} = {f}(c, {at});"
        elif pre:
            body = f"{REG[n]} = {to}; {REG[d]} = {f}(c, {REG[n]});"
    else:
        body = f"u32 a = {at}; {f}(c, a, {REG[d]}); {REG[n]} = {'a' if pre else to};"
    return _plain("{ " + body + " }", True)

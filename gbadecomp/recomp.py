"""Statischer Uebersetzer: gefundener Code wird zu C-Funktionen.

Im Modul gilt eine Uebersetzung immer. Im Arbeitsspeicher nur, solange dort noch genau diese Bytes stehen;
sonst uebernimmt eine andere Fassung oder der Interpreter.
"""
from __future__ import annotations

from .arm import ALL, COND_USES, CONDS, emit_arm, emit_thumb, flow_arm, flow_thumb, text_arm, text_thumb, waits
from .explore import ROM, Found, Layer

MAX_CHUNK = 400                 # Befehle je C-Funktion, haelt den Compiler schnell


class Translator:
    def __init__(self) -> None:
        self.code: list[str] = []
        self.protos: list[str] = []
        self.chunks: list[str] = []
        self.entries: list[str] = []
        self.count = 0
        self._seen: set[tuple[int, bytes]] = set()

    def add(self, src: Found | Layer) -> None:
        ram = isinstance(src, Layer)
        mem = src if ram else src.mem
        run: list[int] = []
        end = -1
        for key in sorted(src.insns):
            a = key & ~1
            if a < end:                                     # ueberlappt mit dem vorigen Befehl
                continue
            cut = run and (key & 1 != run[-1] & 1 or key in src.functions or (ram and a != end) or (len(run) >= MAX_CHUNK and key in src.leaders)
                           or a - (run[0] & ~1) > 0x4000 or len(run) >= 4 * MAX_CHUNK)
            if cut:
                self._chunk(src, mem, run, ram)
                run = []
            run.append(key)
            end = a + src.insns[key]
        if run:
            self._chunk(src, mem, run, ram)

    def _chunk(self, src: Found | Layer, mem, run: list[int], ram: bool) -> None:
        t, first = run[0] & 1, run[0] & ~1
        inside = set(run)
        size = src.insns
        stop = (run[-1] & ~1) + size[run[-1]]
        data = b""
        if ram:
            data = b"".join(mem.half(a).to_bytes(2, "little") for a in range(first, stop, 2))
            if (run[0], data) in self._seen:
                return
            self._seen.add((run[0], data))
        flow = {}
        marks = {run[0]}
        for i, k in enumerate(run):
            a = k & ~1
            kind, to, _ = flow[k] = flow_thumb(mem.half(a), mem.half(a + 2), a) if t else flow_arm(mem.word(a), a)
            if kind in "BC" and to | t in inside:
                marks.add(to | t)
            if k in src.leaders or (i and (run[i - 1] & ~1) + size[run[i - 1]] != a):
                marks.add(k)
        literal = None if ram else lambda a: mem.word(a) if mem.has(a) else None

        # Bloecke rueckwaerts durchgehen: welche Flags werden nach einem Befehl noch gebraucht?
        codes: dict[int, tuple] = {}
        live = ALL
        for i in range(len(run) - 1, -1, -1):
            k = run[i]
            a = k & ~1
            kind = flow[k][0]
            if kind != "N" or i + 1 == len(run) or run[i + 1] in marks:
                live = ALL
            if kind != "N":
                continue
            if t:
                e = emit_thumb(mem.half(a), mem.half(a + 2), a, literal)
                cond = 14
            else:
                op = mem.word(a)
                e, cond = emit_arm(op, a, literal), op >> 28
            if e is None:
                codes[k] = (None, cond)
                live = ALL
                continue
            codes[k] = (e.c(live), cond, e.bus)
            if cond == 14:
                live = live - set(e.sets)
            live = live | set(e.uses) | set(COND_USES[cond])

        def idle(i: int, to: int) -> bool:                      # Warteschleife: springt auf sich selbst zurueck und liest nur
            j = i
            while j > 0 and i - j < 12 and run[j] & ~1 > to and (j == i or run[j] not in marks) and (run[j - 1] & ~1) + size[run[j - 1]] == run[j] & ~1:
                j -= 1
            if run[j] & ~1 != to or (j < i and run[i] in marks) or any(flow[k][0] != "N" or flow[k][2] != size[k] for k in run[j:i]):
                return False
            return waits([mem.half(k & ~1) if t else mem.word(k) for k in run[j:i]], t)

        n = len(self.chunks)
        idles = False
        body: list[str] = []
        pending = 0

        def flush() -> str:
            nonlocal pending
            out = f"T({pending}); " if pending else ""
            pending = 0
            return out

        def go(to: int, near: bool) -> str:
            return f"GOTO({to:#x}, L{to:x});" if near and to | t in inside else f"LEAVE({to:#x});"

        for i, k in enumerate(run):
            a = k & ~1
            kind, to, length = flow[k]
            nxt = a + length
            if k in marks:
                body.append(f"L{a:x}:")
            if t:
                op, op2 = mem.half(a), mem.half(a + 2)
                text = text_thumb(op, op2, a, None if ram else mem.word)
            else:
                op = mem.word(a)
                text = text_arm(op, a, None if ram else mem.word)
            pending += 2 if kind == "L" and t else 1
            cc = "" if t and kind != "C" else CONDS[op >> 8 & 15 if t else op >> 28]
            when = f"if ({cc}) " if cc else ""
            if kind == "N":
                c = codes[k]
                if c[0] is None:
                    out = flush() + f"EXEC({a:#x}, {op:#x});"
                elif c[2]:
                    out = flush() + (f"if ({cc}) {{ {c[0]} }}" if cc else c[0])
                else:
                    out = f"if ({cc}) {{ {c[0]} }}" if cc and c[0] else c[0]
            elif kind in "BC":
                if to | t in inside and to <= a and idle(i, to):
                    idles = True
                    out = flush() + when + f"IDLE({to:#x}, L{to:x});" + (" else idle = 0;" if when else "")
                else:
                    out = flush() + when + go(to, True)
            elif kind in "LK":
                link = f"lr = {nxt | t:#x}; "
                out = flush() + (f"if ({cc}) {{ {link}{go(to, True)} }}" if cc else link + go(to, True))
            elif kind == "S":
                out = flush() + when + f"SWI({to:#x}, {nxt:#x});"
            else:
                out = flush() + self._indirect(op, a, t, cc)
            body.append(f"\t{out}\t/* {text} */" if out else f"\t/* {text} */")
            last = i + 1 == len(run)
            if kind in "BLXS" and not cc and not (kind == "B" and cc):
                continue
            if last or (run[i + 1] & ~1) != nxt:
                body.append(f"\t{flush()}FALL({nxt:#x});")
            elif run[i + 1] in marks and pending:
                body.append(f"\t{flush()}")
        order = [k for k in run if k in marks]
        cases = " ".join(f"case {i}: goto L{k & ~1:x};" for i, k in enumerate(order))
        self.code.append(f"void f{n}(Cpu *c, u32 at) {{ /* {first:08x}-{stop:08x} {'Thumb' if t else 'ARM'} */\n{chr(9) + 'i32 idle = 0;' + chr(10) if idles else ''}\tswitch (at) {{ {cases} }}\n" + "\n".join(body) + "\n}\n"
                         + (f"const u8 b{n}[] = {{{','.join(map(str, data))}}};\n" if ram else ""))
        self.protos.append(f"void f{n}(Cpu *c, u32 at);" + (f" extern const u8 b{n}[];" if ram else ""))
        self.chunks.append(f"{{{first:#x},{stop:#x},f{n},{f'b{n}' if ram else 0}}}")
        self.entries += [f"{{{k:#x},{n},{i}}}" for i, k in enumerate(order)]
        self.count += len(run)

    @staticmethod
    def _indirect(op: int, a: int, t: int, cc: str) -> str:
        if t:
            if op & 0xFF00 == 0x4700:
                r = op >> 3 & 15
                return f"LEAVE_X({f'{a + 4 & ~3:#x}' if r == 15 else REG(r)});"
            if op >> 8 == 0xBD:
                bits = op & 255
                size = 4 * bits.bit_count() + 4
                return f"sp += {size:#x}; {{ u32 to = ldm_pc(c, sp - {size:#x}, {bits:#x}); LEAVE(to & ~1u); }}"
            if op >> 11 == 31:
                return f"{{ u32 to = lr + {(op & 0x7FF) * 2:#x}; lr = {a + 2 | 1:#x}; LEAVE(to & ~1u); }}"
            r = op >> 3 & 15
            x = f"{a + 4:#x}" if r == 15 else REG(r)
            return f"LEAVE(({x}{f' + {a + 4:#x}' if op >> 8 == 0x44 else ''}) & ~1u);"
        if op & 0x0FFFFFF0 == 0x012FFF10 and op & 15 != 15:
            return (f"if ({cc}) " if cc else "") + f"LEAVE_X({REG(op & 15)});"
        if op & 0x0E508000 == 0x08108000 and op >> 16 & 15 != 15 and op & 0x7FFF and not op >> (op >> 16 & 15) & 1:
            bits, r = op & 0xFFFF, REG(op >> 16 & 15)
            size, up, pre = 4 * bits.bit_count(), op >> 23 & 1, op >> 24 & 1
            at = (4 if pre else 0) if up else -size + (0 if pre else 4)
            move = f"{r} {'+=' if up else '-='} {size:#x}; " if op >> 21 & 1 else ""
            body = f"u32 a = {r} {'-' if at < 0 else '+'} {abs(at):#x}; {move}u32 to = ldm_pc(c, a, {bits:#x}); LEAVE(to & ~3u);"
            return (f"if ({cc}) " if cc else "") + "{ " + body + " }"
        return f"EXEC_J({a:#x}, {op:#x});"

    def units(self, size: int = 500_000) -> dict[str, str]:
        """Die Quelle in Stuecken, die sich gleichzeitig uebersetzen lassen"""
        head = '/* Automatisch uebersetzt von gbadecomp, nicht bearbeiten */\n#include "translated.h"\n'
        parts: list[list[str]] = [[]]
        length = 0
        for text in self.code:
            if length > size:
                parts.append([])
                length = 0
            parts[-1].append(text)
            length += len(text)
        out = {f"code{i:03}.c": head + "\n".join(p) + "\n" for i, p in enumerate(parts) if p}
        out["code.c"] = "\n".join(['#include "recomp.h"', *self.protos,
                                   "const Chunk chunks[] = {" + ",\n".join([*self.chunks, "{0,0,0,0}"]) + "};", f"const int n_chunks = {len(self.chunks)};",
                                   "const Entry entries[] = {" + ",".join([*self.entries, "{0,0,0}"]) + "};", f"const int n_entries = {len(self.entries)};", ""])
        return out


def REG(n: int) -> str:
    return f"r{n}" if n < 13 else ("sp", "lr")[n - 13]


__all__ = ["ROM", "Translator"]

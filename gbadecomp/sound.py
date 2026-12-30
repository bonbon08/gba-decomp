"""Musik und Klaenge des verbreiteten Nintendo-Soundtreibers (m4a, auch "Sappy"): Lieder als MIDI, Samples als WAV"""
from __future__ import annotations

import struct
import wave
from pathlib import Path

ROM = 0x08000000
CLOCKS = [*range(25), 28, 30, 32, 36, 40, 42, 44, 48, 52, 54, 56, 60, 64, 66, 68, 72, 76, 78, 80, 84, 88, 90, 92, 96]
DELTA = (0, 1, 4, 9, 16, 25, 36, 49, -64, -49, -36, -25, -16, -9, -4, -1)


class Sappy:
    def __init__(self, data: bytes) -> None:
        self.d = data[:len(data) & ~3]
        self.w = memoryview(self.d).cast("I")
        self.table, self.songs = self._find()

    def _ptr(self, v: int) -> int | None:
        return v - ROM if ROM <= v < ROM + len(self.d) else None

    def _u32(self, at: int) -> int:
        return struct.unpack_from("<I", self.d, at)[0] if 0 <= at <= len(self.d) - 4 else 0

    def _song(self, at: int) -> bool:
        """Kopf eines Lieds: Spurzahl, Prioritaet, Instrumententabelle, Spuren"""
        if at & 3 or at + 8 > len(self.d) or self.d[at] > 16:
            return False
        n = self.d[at]
        if not n:
            return self.d[at + 1] == 0
        if (t := self._ptr(self._u32(at + 4))) is None or t & 3:
            return False
        return all(self._ptr(self._u32(at + 8 + 4 * i)) is not None for i in range(n))

    def _find(self) -> tuple[int, list[int]]:
        """Die laengste Folge von (Zeiger auf Liedkopf, Spielernummer, Spielernummer)"""
        w, best, i, n = self.w, (0, []), 0, len(self.w)
        hi = ROM + len(self.d)
        while i < n - 1:
            if not (ROM < w[i] < hi and w[i + 1] & 0xFFE0FFE0 == 0 and w[i + 1] & 0xFFFF == w[i + 1] >> 16):
                i += 1
                continue
            j, songs = i, []
            while j < n - 1 and ROM < w[j] < hi and w[j + 1] & 0xFFE0FFE0 == 0 and w[j + 1] & 0xFFFF == w[j + 1] >> 16 and self._song(w[j] - ROM):
                songs.append(w[j] - ROM)
                j += 2
            real = sum(1 for s in set(songs) if self.d[s])
            if real >= 5 and real > len({s for s in best[1] if self.d[s]}):
                best = (i * 4, songs)
            i = max(j, i + 1)
        return best

    # --- Lieder ---
    def track(self, at: int, limit: int = 60000) -> tuple[list[tuple[int, bytes]], int, set[int]]:
        """Ereignisse (Zeitpunkt, MIDI ohne Kanal), Laenge, benutzte Instrumente"""
        d, p, now = self.d, at, 0
        out: list[tuple[int, bytes]] = []
        voices: set[int] = set()
        visited: dict[int, int] = {}
        stack: list[int] = []
        last, key, vel, shift, bend = 0, 60, 100, 0, 0
        ties: set[int] = set()

        def arg(q: int) -> int | None:
            return d[q] if q < len(d) and d[q] < 0x80 else None

        for _ in range(limit):
            if p >= len(d):
                break
            if not stack:
                visited.setdefault(p, now)
            c = d[p]
            if c < 0x80:
                if last < 0xBD:
                    break
                c = last                                    # Wiederholung des letzten Befehls
            else:
                p += 1
                if c >= 0xBD:
                    last = c
            if c <= 0xB0:
                now += CLOCKS[c - 0x80]
            elif c == 0xB1:
                break
            elif c == 0xB2:
                to = self._ptr(struct.unpack_from("<I", d, p)[0]) if p + 4 <= len(d) else None
                if to is None:
                    break
                if to in visited:
                    out += [(visited[to], b"\xff\x06\x09loopStart"), (now, b"\xff\x06\x07loopEnd")]
                    break
                p = to
            elif c == 0xB3:
                to = self._ptr(struct.unpack_from("<I", d, p)[0]) if p + 4 <= len(d) else None
                if to is None or len(stack) > 3:
                    break
                stack.append(p + 4)
                p = to
            elif c == 0xB4:
                if stack:
                    p = stack.pop()
            elif c == 0xB5:
                p += 5
            elif c == 0xB9:
                p += 3
            elif c == 0xBB:
                us = 60_000_000 // max(1, d[p] * 2)
                out.append((now, b"\xff\x51\x03" + us.to_bytes(3, "big")))
                p += 1
            elif c == 0xBC:
                shift = d[p] - 256 if d[p] > 127 else d[p]
                p += 1
            elif c in (0xBD, 0xBE, 0xBF, 0xC0, 0xC1, 0xC4):
                v = d[p] & 127
                p += 1
                if c == 0xBD:
                    voices.add(v)
                    out.append((now, bytes((0xC0, v))))
                elif c == 0xC0:
                    out.append((now, bytes((0xE0, 0, v))))
                elif c == 0xC1:
                    out += [(now, bytes((0xB0, 101, 0))), (now, bytes((0xB0, 100, 0))), (now, bytes((0xB0, 6, v)))]
                else:
                    out.append((now, bytes((0xB0, {0xBE: 7, 0xBF: 10, 0xC4: 1}[c], v))))
            elif c == 0xCD:
                p += 2
            elif c in (0xBA, 0xC2, 0xC3, 0xC5, 0xC8):
                p += 1
            elif c == 0xCE:
                if (v := arg(p)) is not None:
                    key = v
                    p += 1
                k = max(0, min(127, key + shift))
                out.append((now, bytes((0x80, k, 0))))
                ties.discard(k)
            elif c >= 0xCF:
                if (v := arg(p)) is not None:
                    key, p = v, p + 1
                    if (v := arg(p)) is not None:
                        vel, p = v, p + 1
                        if (v := arg(p)) is not None:
                            bend, p = v, p + 1
                k = max(0, min(127, key + shift))
                out.append((now, bytes((0x90, k, max(1, vel)))))
                if c == 0xCF:
                    ties.add(k)
                else:
                    out.append((now + CLOCKS[c - 0xCF] + bend, bytes((0x80, k, 0))))
                bend = 0
            else:
                break
        out += [(now, bytes((0x80, k, 0))) for k in ties]
        return out, now, voices

    def midi(self, song: int) -> tuple[bytes, float, set[tuple[int, int]]]:
        """MIDI-Datei, Dauer in Sekunden, benutzte Instrumente (Tabelle, Nummer)"""
        d, n = self.d, self.d[song]
        bank = self._u32(song + 4) - ROM
        chunks, used, length, tempo = [], set(), 0, []
        for i in range(n):
            ev, end, voices = self.track(self._u32(song + 8 + 4 * i) - ROM)
            used |= {(bank, v) for v in voices}
            length = max(length, end)
            tempo += [(t, 60_000_000 / int.from_bytes(e[3:6], "big")) for t, e in ev if e[:2] == b"\xff\x51"]
            channel = i if i < 9 else i + 1 if i < 15 else 15   # Kanal 10 ist bei MIDI das Schlagzeug
            order = {0x80: 0, 0x90: 2}
            ev.sort(key=lambda e: (e[0], order.get(e[1][0], 1)))
            raw, now = bytearray(), 0
            for t, e in ev:
                raw += _var(t - now) + (e if e[0] == 0xFF else bytes((e[0] | channel, *e[1:])))
                now = t
            raw += _var(max(0, end - now)) + b"\xff\x2f\x00"
            chunks.append(b"MTrk" + struct.pack(">I", len(raw)) + bytes(raw))
        tempo.sort()
        seconds, now, bpm = 0.0, 0, 150.0
        for t, b in tempo + [(length, 0)]:
            t = min(t, length)
            seconds += (t - now) / 24 * 60 / bpm
            now, bpm = t, b or bpm
        return b"MThd" + struct.pack(">IHHH", 6, 1, n, 24) + b"".join(chunks), seconds, used

    # --- Samples ---
    def samples(self, used: set[tuple[int, int]]) -> set[int]:
        out: set[int] = set()

        def voice(at: int, depth: int = 0) -> None:
            if at + 12 > len(self.d):
                return
            kind, ptr = self.d[at], self._ptr(self._u32(at + 4))
            if ptr is None:
                return
            if kind & 0xC0 and not depth:
                keys = set(range(128))
                if kind & 0x40:
                    m = self._ptr(self._u32(at + 8))
                    keys = set(self.d[m:m + 128]) if m is not None else set()
                for k in keys:
                    if k < 128:
                        voice(ptr + 12 * k, 1)
            elif kind & 7 == 0 and self.sample(ptr):
                out.add(ptr)

        for bank, n in used:
            voice(bank + 12 * n)
        return out

    def sample(self, at: int) -> tuple[bytes, int, int | None] | None:
        """Vorzeichenbehaftete Werte, Abtastrate beim mittleren C, Schleifenanfang"""
        if at & 3 or at + 16 > len(self.d):
            return None
        kind, status, freq, loop, size = struct.unpack_from("<HHIII", self.d, at)
        if kind > 1 or status & 0x3FFF or not 16 <= size < 1 << 21 or not 0x100000 // 4 <= freq < 0x8000000 or loop > size:
            return None
        if kind == 1:
            out = bytearray()
            for b in range(at + 16, len(self.d), 33):
                if len(out) >= size:
                    break
                block = self.d[b:b + 33]
                v = block[0]
                out.append(v)
                for i in range(1, 64):
                    x = block[1 + (i >> 1)]
                    v = v + DELTA[x & 15 if i & 1 else x >> 4] & 255
                    out.append(v)
            data = bytes(out[:size])
        else:
            data = self.d[at + 16:at + 16 + size]
        return (data, freq >> 10, loop if status & 0x4000 else None) if len(data) == size else None


def _var(n: int) -> bytes:
    out = [n & 127]
    while n := n >> 7:
        out.append(n & 127 | 128)
    return bytes(reversed(out))


def export(data: bytes, out: Path, log=print) -> tuple[int, int]:
    s = Sappy(data)
    if not s.songs:
        log("Kein Nintendo-Soundtreiber (m4a) gefunden. Der Ton laesst sich mit 'record' beim Spielen mitschneiden.")
        return 0, 0
    (out / "lieder").mkdir(parents=True, exist_ok=True)
    (out / "samples").mkdir(exist_ok=True)
    used: set[tuple[int, int]] = set()
    n, rows, seen = 0, [], set()
    for i, song in enumerate(s.songs):
        if not data[song] or song in seen:
            continue
        seen.add(song)
        raw, seconds, voices = s.midi(song)
        used |= voices
        (out / "lieder" / f"{i:04}.mid").write_bytes(raw)
        rows.append(f"{i:04}  {seconds:6.1f} s  {data[song]:2} Spuren  0x{ROM + song:08x}")
        n += 1
    (out / "lieder.txt").write_text("\n".join(rows) + "\n")
    found = s.samples(used)
    for at in sorted(found):
        pcm, rate, loop = s.sample(at)
        with wave.open(str(out / "samples" / f"{ROM + at:08x}{'_schleife' + str(loop) if loop is not None else ''}.wav"), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(1)
            w.setframerate(max(1, rate))
            w.writeframes(bytes(b ^ 128 for b in pcm))
    log(f"Liedtabelle bei 0x{ROM + s.table:08x}: {n} Lieder und Effekte als MIDI, {len(found)} Samples als WAV")
    return n, len(found)

"""Grafik aus dem Modul und aus dem Bildspeicher eines laufenden Spiels"""
from __future__ import annotations

import os
import struct
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from PIL import Image

from .unpack import scan

GRAY = [v for i in range(16) for v in (i * 17,) * 3]


def palette(data: bytes) -> list[int]:
    out = []
    for i in range(0, len(data) & ~1, 2):
        c = data[i] | data[i + 1] << 8
        out += [(c >> s & 31) * 255 // 31 for s in (0, 5, 10)]
    return out


def tiles(data: bytes, wide: int = 16, deep: bool = False, colors: list[int] | None = None) -> Image.Image:
    """Kacheln zu 8x8 Punkten als Bogen; 4 oder (deep) 8 Bit je Punkt"""
    size = 64 if deep else 32
    n = len(data) // size
    wide = max(1, min(wide, n))
    if not deep:
        data = bytes(v for b in data[:n * 32] for v in (b & 15, b >> 4))
    rows = (n + wide - 1) // wide
    out = bytearray(wide * 8 * rows * 8)
    for t in range(n):
        x, y = t % wide * 8, t // wide * 8
        for r in range(8):
            at = (y + r) * wide * 8 + x
            out[at:at + 8] = data[t * 64 + r * 8:t * 64 + r * 8 + 8]
    im = Image.frombytes("P", (wide * 8, rows * 8), bytes(out))
    im.putpalette((colors or ([v for i in range(256) for v in (i,) * 3] if deep else GRAY))[:768])
    return im


def is_palette(d: bytes) -> bool:
    if len(d) not in (32, 64, 512):
        return False
    v = struct.unpack(f"<{len(d) // 2}H", d)
    return not any(x >> 15 for x in v) and len(set(v)) > min(6, len(v) // 8)


def _part(job: tuple[bytes, int, int]) -> list[tuple[int, int, str, bytes]]:
    return list(scan(*job))


def blocks(data: bytes) -> list[tuple[int, int, str, bytes]]:
    """Alle gepackten Bloecke, auf mehrere Kerne verteilt"""
    jobs = max(1, (os.cpu_count() or 2) - 1)
    step = max(1 << 18, len(data) // (jobs * 4) + 3 & ~3)
    with ProcessPoolExecutor(jobs) as pool:
        parts = list(pool.map(_part, [(data, a, min(a + step, len(data))) for a in range(0, len(data), step)]))
    out: list[tuple[int, int, str, bytes]] = []
    for b in (x for p in parts for x in p):
        if not out or b[0] >= out[-1][1]:
            out.append(b)
    return out


def extract(data: bytes, out: Path, log=print) -> int:
    """Gepackte Grafik als PNG. Farben kommen von der naechstgelegenen Palette, das ist eine Vermutung."""
    out.mkdir(parents=True, exist_ok=True)
    found = blocks(data)
    pals = [(a, d) for a, _, _, d in found if is_palette(d)]
    n = 0
    for a, end, kind, d in found:
        if len(d) < 64 or len(d) % 32 or is_palette(d):
            (out / f"{a:07x}_{kind}.bin").write_bytes(d)
            continue
        near = None
        if end + 32 <= len(data) and is_palette(data[end + 3 & ~3:(end + 3 & ~3) + 32]):
            near = data[end + 3 & ~3:(end + 3 & ~3) + 32]
        elif pals:
            p, colors = min(pals, key=lambda x: abs(x[0] - a))
            near = colors if abs(p - a) < 0x4000 else None
        tiles(d, 8 if len(d) in (0x800, 0x1000) else 16 if len(d) >= 512 else 4, colors=palette(near[:32]) if near else None).save(out / f"{a:07x}_{kind}.png")
        n += 1
    log(f"{len(found)} gepackte Bloecke, davon {n} als Kachelbogen und {len(found) - n} als .bin (Paletten, Karten, Sonstiges)")
    return n


# --- Abbild eines laufenden Spiels: Register, Palette, Figuren, Bildspeicher ---
OBJ_W = ((8, 16, 32, 64), (16, 32, 32, 64), (8, 8, 16, 32))
OBJ_H = ((8, 16, 32, 64), (8, 8, 16, 32), (16, 32, 32, 64))


def _put(im: Image.Image, vram: bytes, at: int, deep: bool, bank: int, colors: list[int], x: int, y: int, fx: bool, fy: bool) -> None:
    d = vram[at:at + (64 if deep else 32)]
    if len(d) < (64 if deep else 32):
        return
    px = im.load()
    for j in range(8):
        for i in range(8):
            c = d[j * 8 + i] if deep else d[j * 4 + (i >> 1)] >> (i & 1) * 4 & 15
            if c:
                k = 3 * (c if deep else bank * 16 + c)
                px[x + (7 - i if fx else i), y + (7 - j if fy else j)] = (*colors[k:k + 3], 255)


def snapshot(dump: bytes, out: Path) -> list[Path]:
    """Hintergruende und Figuren mit den richtigen Farben, dazu alle Kacheln"""
    out.mkdir(parents=True, exist_ok=True)
    io = struct.unpack("<512H", dump[:0x400])
    pal, oam, vram = palette(dump[0x400:0x800]), dump[0x800:0xC00], dump[0xC00:0x18C00]
    mode, made = io[0] & 7, []
    for n in range(4):
        if not io[0] >> (8 + n) & 1 or mode > 2 or (mode == 2 and n < 2) or (mode == 1 and n == 3):
            continue
        ctl = io[4 + n]
        chars, base, size, deep = (ctl >> 2 & 3) << 14, (ctl >> 8 & 31) << 11, ctl >> 14, bool(ctl >> 7 & 1)
        if (mode == 1 and n == 2) or mode == 2:
            w = 16 << size
            im = Image.new("RGBA", (w * 8, w * 8))
            for i in range(w * w):
                _put(im, vram, chars + vram[base + i & 0xFFFF] * 64, True, 0, pal, i % w * 8, i // w * 8, False, False)
        else:
            w, h = 64 if size & 1 else 32, 64 if size & 2 else 32
            im = Image.new("RGBA", (w * 8, h * 8))
            for y in range(h):
                for x in range(w):
                    screen = (x >> 5) + (y >> 5) * (2 if size == 3 else 1)
                    at = base + screen * 0x800 + (y & 31) * 64 + (x & 31) * 2 & 0xFFFF
                    e = vram[at] | vram[at + 1] << 8
                    _put(im, vram, chars + (e & 1023) * (64 if deep else 32), deep, e >> 12, pal, x * 8, y * 8, bool(e >> 10 & 1), bool(e >> 11 & 1))
        made.append(out / f"hintergrund{n}.png")
        im.save(made[-1])
    seen = set()
    for i in range(128):
        a, b, c = struct.unpack_from("<3H", oam, i * 8)
        if a >> 8 & 3 == 2 or a >> 14 == 3 or a >> 10 & 3 == 3 or (a & 255) in range(160, 192):
            continue
        w, h, deep = OBJ_W[a >> 14][b >> 14], OBJ_H[a >> 14][b >> 14], bool(a >> 13 & 1)
        key = (c & 0xF3FF, w, h)
        if key in seen:
            continue
        seen.add(key)
        im, t = Image.new("RGBA", (w, h)), c & 1023
        step = (w >> 3 << deep) if io[0] >> 6 & 1 else 32
        for y in range(h >> 3):
            for x in range(w >> 3):
                _put(im, vram, 0x10000 + ((t + y * step + (x << deep)) & 1023) * 32, deep, c >> 12, pal[768:], x * 8, y * 8, False, False)
        if im.getbbox():
            made.append(out / f"figur_{i:03}.png")
            im.save(made[-1])
    for name, part, colors in (("kacheln_hintergrund", vram[:0x10000], pal), ("kacheln_figuren", vram[0x10000:], pal[768:])):
        made.append(out / f"{name}.png")
        tiles(part, 32, colors=colors[:48]).save(made[-1])
    im = Image.new("RGB", (16, 32))
    im.putdata([tuple(pal[i:i + 3]) for i in range(0, 1536, 3)])
    made.append(out / "palette.png")
    im.resize((256, 512), Image.NEAREST).save(made[-1])
    return made

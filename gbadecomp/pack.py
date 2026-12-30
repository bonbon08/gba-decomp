"""Grafikpakete: vom Spiel benutzte Grafiken als PNG ablegen und HD-Fassungen wieder einpacken."""
from __future__ import annotations

import os
import struct
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image, ImageChops, ImageFilter

MAX_SIDE = 4096


class PackError(Exception):
    pass


def read_dump(data: bytes) -> dict[int, Image.Image]:
    if data[:4] != b"GBDP":
        raise PackError("keine Grafik-Mitschrift")
    out, pos = {}, 8
    for _ in range(struct.unpack_from("<I", data, 4)[0]):
        if pos + 16 > len(data):
            raise PackError("Mitschrift ist abgeschnitten")
        key, w, h = struct.unpack_from("<QII", data, pos)
        pos += 16
        if not (0 < w <= MAX_SIDE and 0 < h <= MAX_SIDE) or pos + w * h * 4 > len(data):
            raise PackError("Mitschrift ist beschaedigt")
        out[key] = Image.frombytes("RGBA", (w, h), data[pos:pos + w * h * 4], "raw", "BGRA")
        pos += w * h * 4
    return out


def merge(dumps: list[Path]) -> dict[int, Image.Image]:
    """Mehrere Mitschriften ergaenzen sich: was in einer verdeckt war, kommt aus der anderen"""
    merged: dict[int, Image.Image] = {}
    for d in dumps:
        for key, img in read_dump(d.read_bytes()).items():
            old = merged.get(key)
            if old is not None and old.size == img.size:
                img.alpha_composite(old)
            merged[key] = img
    return merged


def enough(img: Image.Image, min_pixels: int = 24) -> bool:
    return sum(img.getchannel("A").histogram()[1:]) >= min_pixels


def extract(dumps: list[Path], out: Path) -> int:
    """Schreibt <hash>.png; vorhandene Bilder werden ergaenzt."""
    out.mkdir(parents=True, exist_ok=True)
    n = 0
    for key, img in merge(dumps).items():
        path = out / f"{key:016x}.png"
        if path.exists():
            with Image.open(path) as old:
                if old.size == img.size:
                    img.alpha_composite(old.convert("RGBA"))
        if enough(img):
            img.save(path)
            n += 1
    return n


def _differ(a: Image.Image, b: Image.Image) -> Image.Image:
    """Maske: 255, wo sich die Bilder unterscheiden"""
    r, g, b, a = ImageChops.difference(a, b).split()
    return ImageChops.lighter(ImageChops.lighter(r, g), ImageChops.lighter(b, a)).point([0] + [255] * 255)


def _epx(img: Image.Image) -> Image.Image:
    """Verdoppelt und schraegt Treppen ab (EPX)"""
    w, h = img.size

    def moved(x: int, y: int) -> Image.Image:
        out = img.copy()
        out.paste(img, (x, y))
        return out
    up, down, left, right = moved(0, 1), moved(0, -1), moved(1, 0), moved(-1, 0)
    corner = ImageChops.darker(_differ(up, down), _differ(left, right))
    out = img.resize((w * 2, h * 2), Image.NEAREST)
    for x, y, side, end in ((0, 0, left, up), (1, 0, right, up), (0, 1, left, down), (1, 1, right, down)):
        part = Image.composite(side, img, ImageChops.darker(corner, ImageChops.invert(_differ(side, end))))
        # jeden zweiten Punkt setzen: Maske mit einem Punkt je 2x2-Feld
        dot = Image.new("L", (2, 2))
        dot.putpixel((x, y), 255)
        mask = Image.frombytes("L", (w * 2, h * 2), (dot.crop((0, 0, 2, 1)).tobytes() * w + dot.crop((0, 1, 2, 2)).tobytes() * w) * h)
        out.paste(part.resize((w * 2, h * 2), Image.NEAREST), (0, 0), mask)
    return out


PAD = 4          # so viele Punkte Rand, damit benachbarte Bilder im Stapel nicht ineinander laufen


def _stack(images: list[Image.Image]) -> list[Image.Image]:
    """Vierfach: Kanten geglaettet, Farbstufen weich. Alle Bilder sind gleich gross und werden untereinander in einem Zug gerechnet."""
    w, h = images[0].size
    rows = []
    for img in images:
        d = img.tobytes()
        line = [d[y:y + 4] * PAD + d[y:y + w * 4] + d[y + w * 4 - 4:y + w * 4] * PAD for y in range(0, len(d), w * 4)]
        rows += [line[0]] * PAD + line + [line[-1]] * PAD
    big = _epx(_epx(Image.frombytes("RGBA", (w + 2 * PAD, len(rows)), b"".join(rows))))
    alpha, rgb = big.getchannel("A"), big.convert("RGB")
    soft = rgb.filter(ImageFilter.GaussianBlur(1.6)).filter(ImageFilter.UnsharpMask(3, 90, 0))
    inner = alpha
    if alpha.getextrema()[0] < 255:                  # Rand zu durchsichtigen Stellen nicht mit deren Schwarz mischen
        for _ in range(4):                           # wie MinFilter(9), aber viel schneller
            inner = inner.filter(ImageFilter.MinFilter(3))
    out = Image.composite(soft, rgb, inner)
    out.putalpha(alpha)
    step = (h + 2 * PAD) * 4
    return [out.crop((PAD * 4, i * step + PAD * 4, (PAD + w) * 4, i * step + (PAD + h) * 4)) for i in range(len(images))]


def enlarge(images: dict) -> dict:
    """Automatische 4x-Fassung als Ausgangspunkt"""
    sizes: dict[tuple[int, int], list] = {}
    for key, img in images.items():
        sizes.setdefault(img.size, []).append(key)
    jobs = []
    for (w, h), keys in sizes.items():
        n = max(1, 200_000 // ((w + 2 * PAD) * (h + 2 * PAD)))
        jobs += [keys[i:i + n] for i in range(0, len(keys), n)]
    with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        done = pool.map(lambda keys: _stack([images[k] for k in keys]), jobs)
        return {k: img for keys, part in zip(jobs, done) for k, img in zip(keys, part)}


def upscale(src: Path, out: Path) -> int:
    out.mkdir(parents=True, exist_ok=True)
    images = {}
    for p in sorted(src.glob("*.png")):
        with Image.open(p) as i:
            images[p.name] = i.convert("RGBA")
    for name, img in enlarge(images).items():
        img.save(out / name)
    return len(images)


def _item(key: int, small: Image.Image, big: Image.Image) -> bytes:
    # nie gesehene Pixel bleiben durchsichtig, dort zeigt das Spiel sein eigenes Bild
    seen = small.getchannel("A").resize(big.size, Image.NEAREST)
    big.putalpha(ImageChops.darker(big.getchannel("A"), seen.point([0] + [255] * 255)))
    return struct.pack("<QII", key, *small.size) + big.tobytes("raw", "BGRA")


def build(orig: Path, hd: Path, out: Path) -> tuple[int, int]:
    """Packt alle Bilder aus `hd`, zu denen es ein Original gibt; der Massstab muss einheitlich sein."""
    items, scale = [], 0
    for p in sorted(hd.glob("*.png")):
        ref = orig / p.name
        if not ref.exists():
            raise PackError(f"{p.name}: kein Original in {orig}")
        with Image.open(ref) as r, Image.open(p) as b:
            r, b = r.convert("RGBA"), b.convert("RGBA")
        s = b.width // r.width
        if not 1 <= s <= 8 or b.size != (r.width * s, r.height * s) or (scale and s != scale):
            raise PackError(f"{p.name}: Groesse {b.size} ist kein einheitliches Vielfaches von {r.size}")
        scale = s
        items.append(_item(int(p.stem, 16), r, b))
    if not items:
        raise PackError(f"keine PNG-Dateien in {hd}")
    out.write_bytes(b"GBPK" + struct.pack("<II", scale, len(items)) + b"".join(items))
    return len(items), scale


def automatic(dumps: list[Path], out: Path) -> tuple[int, int]:
    """Mitschrift, automatische Vergroesserung und Paket in einem Schritt"""
    images = {k: img for k, img in merge(dumps).items() if enough(img)}
    if not images:
        raise PackError("Mitschrift enthaelt keine Grafik")
    big = enlarge(images)
    out.write_bytes(b"GBPK" + struct.pack("<II", 4, len(big)) + b"".join(_item(k, images[k], big[k]) for k in sorted(big)))
    return len(big), 4

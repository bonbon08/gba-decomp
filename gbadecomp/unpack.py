"""Entpacker fuer die BIOS-Formate: LZ77, Huffman, Lauflaengen"""
from __future__ import annotations


def lz77(d: bytes, at: int, limit: int = 1 << 20) -> tuple[bytes, int] | None:
    """Entpackte Daten und Ende im Original; None, wenn dort kein gueltiger Block steht"""
    size = int.from_bytes(d[at + 1:at + 4], "little")
    if d[at] != 0x10 or not 8 <= size <= limit:
        return None
    out, p, n = bytearray(), at + 4, len(d)
    while len(out) < size:
        if p >= n:
            return None
        flags = d[p]
        p += 1
        if not flags and len(out) + 8 <= size and p + 8 <= n:
            out += d[p:p + 8]
            p += 8
            continue
        for bit in (128, 64, 32, 16, 8, 4, 2, 1):
            if len(out) >= size:
                break
            if flags & bit:
                if p + 1 >= n:
                    return None
                x = d[p] << 8 | d[p + 1]
                p += 2
                back, count = (x & 0xFFF) + 1, (x >> 12) + 3
                if back > len(out):
                    return None
                if back >= count:
                    out += out[-back:len(out) - back + count]
                else:
                    piece = out[-back:]
                    out += (piece * (count // back + 1))[:count]
            else:
                if p >= n:
                    return None
                out.append(d[p])
                p += 1
    return bytes(out[:size]), p


def rle(d: bytes, at: int, limit: int = 1 << 20) -> tuple[bytes, int] | None:
    size = int.from_bytes(d[at + 1:at + 4], "little")
    if d[at] != 0x30 or not 8 <= size <= limit:
        return None
    out, p = bytearray(), at + 4
    while len(out) < size:
        if p + 1 >= len(d):
            return None
        f = d[p]
        if f & 128:
            out += d[p + 1:p + 2] * ((f & 127) + 3)
            p += 2
        else:
            out += d[p + 1:p + 2 + f]
            p += 2 + f
    return (bytes(out), p) if len(out) == size else None


def huffman(d: bytes, at: int, limit: int = 1 << 20) -> tuple[bytes, int] | None:
    size, bits = int.from_bytes(d[at + 1:at + 4], "little"), d[at] & 15
    if d[at] not in (0x24, 0x28) or not 8 <= size <= limit or at + 6 > len(d):
        return None
    root, node = at + 5, at + 5
    p = at + 4 + (d[at + 4] + 1) * 2
    top = p
    out, have, buf = bytearray(), 0, 0
    while len(out) < size:
        if p + 4 > len(d):
            return None
        w = int.from_bytes(d[p:p + 4], "little")
        p += 4
        for i in range(31, -1, -1):
            right, v = w >> i & 1, d[node]
            nxt = (node & ~1) + ((v & 63) + 1) * 2 + right
            if nxt >= top:
                return None
            if v & (64 if right else 128):
                if d[nxt] >> bits:
                    return None
                buf |= d[nxt] << have
                have += bits
                if have == 8:
                    out.append(buf)
                    buf = have = 0
                    if len(out) >= size:
                        break
                node = root
            else:
                node = nxt
    return bytes(out), p


def scan(d: bytes, start: int = 0, end: int | None = None):
    """Alle gepackten Bloecke: (Anfang, Ende, Art, Daten). Zufallstreffer fallen durch die Groessenpruefung und das Dekodieren weg."""
    words = memoryview(d[:len(d) & ~3]).cast("I")
    skip = 0
    for i in range(start >> 2, (len(words) if end is None else end >> 2)):
        w = words[i]
        kind = w & 255
        if kind not in (0x10, 0x24, 0x28, 0x30) or i * 4 < skip:
            continue
        size = w >> 8
        if size < 32 or size > 0x40000 or size & 3:
            continue
        got = (lz77 if kind == 0x10 else rle if kind == 0x30 else huffman)(d, i * 4)
        if got is None or got[1] - i * 4 > size * 1.13 + 8 or (kind != 0x10 and got[1] - i * 4 > size):
            continue
        skip = got[1]
        yield i * 4, got[1], {0x10: "lz", 0x30: "rle"}.get(kind, "huff"), got[0]

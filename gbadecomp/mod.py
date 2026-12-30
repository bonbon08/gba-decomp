"""Mods fuer fertige Spiele anlegen (docs/MODS.md): mod.txt, Aenderungen am Modul und das ZIP zum Weitergeben."""
import struct
import zipfile
from pathlib import Path

from . import rom
from .port import rom_id

GAP = 8          # so nahe Aenderungen werden zusammengefasst


def diff(old: bytes, new: bytes) -> list[tuple[int, bytes]]:
    if len(old) != len(new):
        raise ValueError(f"Original und geaenderte Fassung sind verschieden gross ({len(old)} und {len(new)} Bytes)")
    spans: list[list[int]] = []
    for block in range(0, len(old), 256):
        if old[block:block + 256] == new[block:block + 256]:
            continue
        for i in range(block, min(block + 256, len(old))):
            if old[i] != new[i]:
                if spans and i - spans[-1][1] <= GAP:
                    spans[-1][1] = i + 1
                else:
                    spans.append([i, i + 1])
    return [(a, new[a:b]) for a, b in spans]


def write_patch(old: bytes, new: bytes, out: Path) -> int:
    """Nur die geaenderten Bytes, nichts vom Original. Die neue Fassung darf laenger sein."""
    if len(old) < len(new) <= 32 << 20:
        parts = [*diff(old, new[:len(old)]), (len(old), new[len(old):])]
    else:
        parts = diff(old, new)
    out.write_bytes(b"GBAPATCH" + struct.pack("<Q", int(rom_id(old), 16)) + b"".join(struct.pack("<II", at, len(d)) + d for at, d in parts))
    return sum(len(d) for _, d in parts)


def create(root: Path, original: Path, changed: Path | None = None, name: str | None = None, info: str | None = None) -> list[str]:
    """Legt den Ordner an und ergaenzt ihn; eine vorhandene mod.txt bleibt."""
    old = rom.load(original).data
    root.mkdir(parents=True, exist_ok=True)
    said = []
    text = root / "mod.txt"
    if not text.exists():
        text.write_text(f"name {name or root.name}\ninfo {info or 'Kurze Beschreibung'}\nid {rom_id(old)}\n"
                        "# poke ADRESSE BYTES                       jedes Bild setzen, z. B. poke 03001234 09\n"
                        "# poke ADRESSE BYTES wenn ADRESSE BYTES    nur solange dort diese Bytes stehen\n"
                        "# patch ADRESSE ALT NEU                    ersetzen, sobald dort ALT steht\n")
        said.append(f"{text} angelegt")
    if changed:
        out = root / "modul.patch"
        said.append(f"{out}: {write_patch(old, rom.load(changed).data, out)} Bytes geaendert")
    return said


def pack(root: Path) -> Path:
    out = root.with_name(root.name + ".zip")
    files = [root / "mod.txt", *sorted(root.glob("*.patch")), root / "pack.bin"]
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for f in files:
            if f.is_file():
                z.write(f, f"{root.name}/{f.relative_to(root)}")
    return out

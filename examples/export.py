#!/usr/bin/env python3
"""Beispiel: Grafik und Musik aus einem Modul exportieren und auf einer Seite zeigen.

    python examples/export.py spiel.gba -o export
    python examples/export.py spiel.gba -o export --seconds 60 --input eingabe.txt

Danach export/index.html im Browser oeffnen. Das Exportierte gehoert den Rechteinhabern des Spiels: nicht weitergeben.
"""
import argparse
import html
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from PIL import Image  # noqa: E402

from gbadecomp import rom  # noqa: E402
from gbadecomp.cli import main as gbadecomp  # noqa: E402

STYLE = """:root{color-scheme:light dark}body{font:16px/1.5 system-ui,sans-serif;max-width:70rem;margin:2rem auto;padding:0 1rem}
.bilder{display:flex;flex-wrap:wrap;gap:12px;align-items:end}figure{margin:0;max-width:100%}
img{image-rendering:pixelated;background:repeating-conic-gradient(#8883 0 25%,#0000 0 50%) 0 0/16px 16px;max-width:100%}
figcaption{font-size:.8rem;opacity:.75;overflow-wrap:anywhere}audio{width:100%;max-width:30rem;display:block}li{margin:.4rem 0}"""


def step(*args) -> None:
    print("$ gbadecomp", *args)
    if gbadecomp([str(a) for a in args]):
        raise SystemExit(1)


def interesting(files: list[Path], most: int) -> list[Path]:
    """Die groessten Bilder mit den meisten Farben zuerst, einfarbige gar nicht"""
    rated = []
    for p in files:
        with Image.open(p) as im:
            colors = len(im.convert("RGB").getcolors(1 << 24) or [])
            if colors > 2:
                rated.append((min(colors, 64) * (im.width * im.height) ** .5, p))
    return [p for _, p in sorted(rated, reverse=True)[:most]]


def pictures(root: Path, files: list[Path]) -> str:
    out = []
    for p in files:
        with Image.open(p) as im:
            zoom = max(1, min(4, 256 // max(im.size)))
            size = f'width="{im.width * zoom}" height="{im.height * zoom}"'
        name = html.escape(p.relative_to(root).as_posix())
        out.append(f'<figure><img src="{name}" {size} alt="" loading="lazy"><figcaption>{name}</figcaption></figure>')
    return f'<div class="bilder">{"".join(out)}</div>'


def sounds(root: Path, files: list[Path]) -> str:
    names = [html.escape(p.relative_to(root).as_posix()) for p in files]
    return "<ul>" + "".join(f'<li>{n}<audio controls preload="none" src="{n}"></audio></li>' for n in names) + "</ul>"


def main() -> None:
    ap = argparse.ArgumentParser(description="Grafik und Musik aus einem GBA-Modul exportieren")
    ap.add_argument("modul", type=Path)
    ap.add_argument("-o", type=Path, required=True, help="Zielordner")
    ap.add_argument("--seconds", type=int, default=30, help="so lange laeuft das Spiel fuer Bild und Mitschnitt")
    ap.add_argument("--input", type=Path, help="Eingabeskript, damit das Spiel ueber den Titel hinauskommt")
    a = ap.parse_args()
    run = ["--frames", a.seconds * 60, *(["--input", a.input] if a.input else [])]

    # Grafik: was gepackt im Modul liegt, und was das laufende Spiel gerade zeigt
    step("gfx", a.modul, "-o", a.o / "grafik")
    step("snapshot", a.modul, "-o", a.o / "laufend", *run)
    # Musik: Lieder als MIDI und Samples als WAV, dazu der Ton des laufenden Spiels, gemischt und je Kanal
    step("sound", a.modul, "-o", a.o / "klang")
    step("record", a.modul, "-o", a.o / "mitschnitt" / "alles.wav", *run)
    step("record", a.modul, "-o", a.o / "mitschnitt" / "kanal.wav", "--stems", *run)

    packed, live = sorted((a.o / "grafik").glob("*.png")), sorted((a.o / "laufend").glob("*.png"))
    midi, samples = sorted((a.o / "klang").rglob("*.mid")), sorted((a.o / "klang").rglob("*.wav"))
    title = html.escape(rom.load(a.modul).title)
    parts = [f"<h1>{title}</h1>",
             "<h2>Das laufende Spiel</h2>", pictures(a.o, live),
             f"<h2>Gepackte Grafik</h2><p>{len(packed)} Kachelbögen, hier die auffälligsten. Die Farben sind geschätzt.</p>", pictures(a.o, interesting(packed, 40)),
             "<h2>Mitschnitt</h2>", sounds(a.o, sorted((a.o / "mitschnitt").glob("*.wav"))),
             f"<h2>Lieder</h2><p>{len(midi)} MIDI-Dateien für jedes Musikprogramm.</p><ul>" + "".join(f'<li><a href="{p.relative_to(a.o).as_posix()}">{p.name}</a></li>' for p in midi[:200]) + "</ul>",
             f"<h2>Samples</h2><p>{len(samples)} Stück, hier die längsten.</p>", sounds(a.o, sorted(samples, key=lambda p: -p.stat().st_size)[:30])]
    (a.o / "index.html").write_text(f'<!doctype html><html lang="de"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>{title}</title><style>{STYLE}</style>{"".join(parts)}</html>', encoding="utf-8")
    print(f"{a.o / 'index.html'}: {len(packed) + len(live)} Bilder, {len(midi)} Lieder, {len(samples)} Samples")


if __name__ == "__main__":
    main()

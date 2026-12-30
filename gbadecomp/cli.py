"""Befehlszeile"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from . import decompile, disasm, explore, gfx, port, rom, sound


def _found(r: rom.Rom, learned: Path | None) -> explore.Found:
    return explore.explore_rom(r.data[:r.used + 3 & ~3], port.learned_entries(learned / "learn") if learned else set())


def cmd_info(a) -> None:
    for p in a.module:
        r = rom.load(p)
        s = sound.Sappy(r.data)
        print(f"{r.name}\n  Titel: {r.title}   Kennung: {r.code}   Fassung: {r.data[0xBC]}   Kopf: {'in Ordnung' if r.header_ok else 'Pruefsumme falsch'}\n"
              f"  Groesse: {len(r.data) / (1 << 20):g} MB, belegt {r.used / (1 << 20):.1f} MB\n  Spielstand: {r.save}{'   Echtzeituhr' if r.clock else ''}\n"
              f"  Klang: {f'Nintendo-Treiber (m4a), {len(s.songs)} Eintraege' if s.songs else 'eigener Treiber'}")


def cmd_disasm(a) -> None:
    f = _found(rom.load(a.modul), a.learned)
    low, high = 0, 1 << 32
    if a.range:
        x, _, y = a.range.partition("-")
        low, high = int(x, 16), int(y, 16) + 1
    if a.o:
        a.o.parent.mkdir(parents=True, exist_ok=True)
        with open(a.o, "w") as out:
            n = disasm.listing(f, out, low, high)
        print(f"{a.o}: {n} Befehle, {sum(low <= k < high for k in f.functions)} Funktionen")
    else:
        disasm.listing(f, sys.stdout, low, high)


def cmd_decompile(a) -> None:
    f = _found(rom.load(a.modul), a.learned)
    print(f"{a.o}: {decompile.decompile(f, a.o, decompile.find_ghidra(a.ghidra), {int(x, 16) & ~1 for x in a.only} or None)}")


def cmd_gfx(a) -> None:
    gfx.extract(rom.load(a.modul).data, a.o)


def cmd_sound(a) -> None:
    sound.export(rom.load(a.modul).data, a.o)


def _headless(a, extra: list[str]) -> str:
    """Laesst das Spiel ohne Fenster laufen"""
    r = rom.load(a.modul)
    with tempfile.TemporaryDirectory() as t:
        exe, game = Path(t) / "gba", Path(t) / "spiel.gba"
        port.build(exe)
        game.write_bytes(r.data)
        cmd = [str(exe), str(game), "--frames", str(a.frames), *extra]
        if a.input:
            cmd += ["--input", str(a.input)]
        p = subprocess.run(cmd, capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": t})
        if p.returncode:
            raise port.PortError(p.stderr.strip() or p.stdout.strip())
        return p.stdout.strip()


def cmd_snapshot(a) -> None:
    from PIL import Image
    a.o.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as t:
        _headless(a, ["--dump", f"{t}/abbild.bin", "--shots", t, "--every", str(a.frames)])
        for p in Path(t).glob("*.ppm"):
            Image.open(p).save(a.o / "bild.png")
        made = gfx.snapshot((Path(t) / "abbild.bin").read_bytes(), a.o)
    print(f"{a.o}: bild.png und {len(made)} weitere Bilder")


def cmd_record(a) -> None:
    a.o.parent.mkdir(parents=True, exist_ok=True)
    _headless(a, ["--wav", str(a.o), "--channels", str(a.channels)])
    print(f"{a.o}: {a.frames / 59.73:.0f} Sekunden")


def cmd_port(a) -> None:
    r = rom.load(a.modul)
    out = a.o or Path("out/port") / port.safe(r.name)
    exe = port.port(r, out, a.input, a.frames, a.play)
    print(f"Programm: {exe} {out / (exe.name + '.gba')}\nC-Quelltext: {out / 'src'}")


def cmd_bundle(a) -> None:
    exe = port.bundle(rom.load(a.modul), a.learned, a.o, a.optionen)
    print(f"{exe}: {exe.stat().st_size / 1e6:.1f} MB. Enthaelt das Spiel, nicht weitergeben.")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="gbadecomp", description="GBA-Module zerlegen und Spiele nach C uebersetzen")
    sub = ap.add_subparsers(dest="cmd", required=True)

    def add(name: str, run, text: str, many: bool = False):
        p = sub.add_parser(name, help=text, description=text)
        p.set_defaults(run=run)
        if many:
            p.add_argument("module", nargs="+", type=Path, help=".gba oder .zip")
        else:
            p.add_argument("modul", type=Path, help=".gba oder .zip")
        return p

    add("info", cmd_info, "Kopf, Spielstandspeicher und Klangtreiber anzeigen", True)
    p = add("disasm", cmd_disasm, "Assembler-Listing")
    p.add_argument("-o", type=Path)
    p.add_argument("--range", help="Bereich, etwa 08000000-0800ffff")
    p.add_argument("--learned", type=Path, help="Ordner von 'port': nimmt das Gelernte dazu")
    p = add("decompile", cmd_decompile, "Pseudo-C ueber Ghidra")
    p.add_argument("-o", type=Path, required=True)
    p.add_argument("--only", nargs="+", default=[], metavar="ADRESSE", help="nur diese Funktionen")
    p.add_argument("--learned", type=Path)
    p.add_argument("--ghidra", type=Path)
    p = add("gfx", cmd_gfx, "gepackte Grafik als PNG")
    p.add_argument("-o", type=Path, required=True)
    p = add("sound", cmd_sound, "Lieder als MIDI und Samples als WAV")
    p.add_argument("-o", type=Path, required=True)
    for name, run, text, frames in (("snapshot", cmd_snapshot, "Spiel laufen lassen und Ebenen, Figuren und Kacheln als PNG ablegen", 1200),
                                    ("record", cmd_record, "Spiel laufen lassen und den Ton als WAV aufnehmen", 3600)):
        p = add(name, run, text)
        p.add_argument("-o", type=Path, required=True)
        p.add_argument("--frames", type=int, default=frames, help="60 Bilder sind eine Sekunde")
        p.add_argument("--input", type=Path, help="Eingabeskript")
    p.add_argument("--channels", type=lambda s: int(s, 0), default=63, help="Summe aus 1, 2, 4, 8 (Tongeneratoren) und 16, 32 (Samples)")
    p = add("port", cmd_port, "Spiel messen und nach C uebersetzen")
    p.add_argument("-o", type=Path)
    p.add_argument("--play", action="store_true", help="selbst spielen, dabei wird gelernt")
    p.add_argument("--input", type=Path, action="append", default=[], help="Eingabeskript; ohne --play und --input spielt der Zufall")
    p.add_argument("--frames", type=int, default=5000)
    p = add("bundle", cmd_bundle, "alles in eine Programmdatei packen")
    p.add_argument("--learned", type=Path, required=True, help="Ordner von 'port'")
    p.add_argument("-o", type=Path, required=True)
    p.add_argument("--optionen", nargs=argparse.REMAINDER, default=[], help="Startoptionen fuer das Programm (als Letztes)")
    a = ap.parse_args(argv)
    try:
        a.run(a)
    except (rom.RomError, port.PortError, decompile.GhidraError, OSError, ValueError) as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    except BrokenPipeError:
        return 0
    return 0

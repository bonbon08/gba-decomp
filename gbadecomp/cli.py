"""Befehlszeile"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import decompile, disasm, explore, gfx, mod, pack, port, rom, sound, targets, viewer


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


STEMS = {"rechteck1": 1, "rechteck2": 2, "welle": 4, "rauschen": 8, "samples-a": 16, "samples-b": 32}


def cmd_record(a) -> None:
    a.o.parent.mkdir(parents=True, exist_ok=True)
    def one(stem: tuple[str, int]) -> Path:
        out = a.o.with_stem(f"{a.o.stem}-{stem[0]}") if stem[0] else a.o
        _headless(a, ["--wav", str(out), "--channels", str(stem[1])])
        return out
    with ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as pool:
        for out in pool.map(one, STEMS.items() if a.stems else [("", a.channels)]):
            print(f"{out}: {a.frames / 59.73:.0f} Sekunden")


def cmd_port(a) -> None:
    r = rom.load(a.modul)
    out = a.o or Path("out/port") / port.safe(r.name)
    exe = port.port(r, out, a.input, a.frames, a.play, measure=not a.translate)
    print(f"Programm: {exe} {out / (exe.name + '.gba')}\nC-Quelltext: {out / 'src'}")


def cmd_bundle(a) -> None:
    exe = port.bundle(rom.load(a.modul), a.learned, a.o, a.optionen, profile=a.profile, pack=a.pack, demo=a.demo, target=a.target)
    print(f"{exe}: {exe.stat().st_size / 1e6:.1f} MB. Enthaelt das Spiel, nicht weitergeben.")


def cmd_view(a) -> None:
    a.o.parent.mkdir(parents=True, exist_ok=True)
    r = rom.load(a.modul)
    a.o.write_text(viewer.build(r.data[:r.used], r.name, int(a.at, 16) & 0x1FFFFFF), encoding="utf-8")
    print(f"{a.o}: im Browser oeffnen. Enthaelt die Daten des Moduls, nicht weitergeben.")


def cmd_pack(a) -> None:
    if a.hd:
        n, scale = pack.build(a.hd.parent / "orig", a.hd, a.o)
        print(f"{a.o}: {n} Grafiken, {scale}fach")
    elif not a.dumps:
        raise pack.PackError("Mitschrift angeben oder --hd ORDNER")
    elif a.auto:
        n, scale = pack.automatic(a.dumps, a.o)
        print(f"{a.o}: {n} Grafiken, {scale}fach")
    else:
        n = pack.extract(a.dumps, a.o / "orig")
        if (a.o / "hd").exists():
            print(f"{a.o / 'orig'}: {n} Grafiken; {a.o / 'hd'} gibt es schon und bleibt unveraendert")
        else:
            pack.upscale(a.o / "orig", a.o / "hd")
            print(f"{n} Grafiken: Originale in {a.o / 'orig'}, Vergroesserungen zum Bearbeiten in {a.o / 'hd'}")


def cmd_mod(a) -> None:
    for line in mod.create(a.o, a.modul, a.changed, a.name, a.info):
        print(line)
    if a.pack:
        shutil.copyfile(a.pack, a.o / "pack.bin")
    if a.zip:
        print(mod.pack(a.o))


def cmd_gui(a) -> int:
    from . import gui
    return gui.main(a.dateien, a.root)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="gbadecomp", description="GBA-Module zerlegen und Spiele nach C uebersetzen")
    sub = ap.add_subparsers(dest="cmd", required=True)

    def add(name: str, run, text: str, many: bool | None = False):
        p = sub.add_parser(name, help=text, description=text)
        p.set_defaults(run=run)
        if many is None:
            pass
        elif many:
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
    p.add_argument("--stems", action="store_true", help="jeden Kanal in eine eigene Datei")
    p = add("view", cmd_view, "HTML-Seite, um ungepackte Grafik im Modul zu suchen")
    p.add_argument("-o", type=Path, required=True)
    p.add_argument("--at", default="0", help="Anfang (hex)")
    p = add("pack", cmd_pack, "Grafikpaket bauen (Mitschrift mit --dump-gfx)", None)
    p.add_argument("dumps", nargs="*", type=Path, help="Mitschriften")
    p.add_argument("-o", type=Path, required=True)
    p.add_argument("--auto", action="store_true", help="Mitschrift automatisch vergroessern und packen")
    p.add_argument("--hd", type=Path, help="bearbeitete Bilder packen; daneben liegt der Ordner orig")
    p = add("mod", cmd_mod, "Mod anlegen, auch aus einer geaenderten Fassung des Moduls")
    p.add_argument("changed", nargs="?", type=Path, help="geaenderte Fassung")
    p.add_argument("-o", type=Path, required=True, help="Ordner des Mods")
    p.add_argument("--name")
    p.add_argument("--info")
    p.add_argument("--pack", type=Path, help="Grafikpaket beilegen")
    p.add_argument("--zip", action="store_true", help="ZIP zum Weitergeben schreiben")
    p = add("gui", cmd_gui, "grafische Oberflaeche", None)
    p.add_argument("dateien", nargs="*", type=Path)
    p.add_argument("--root", type=Path, help="Projektordner")
    p = add("port", cmd_port, "Spiel messen und nach C uebersetzen")
    p.add_argument("-o", type=Path)
    how = p.add_mutually_exclusive_group()
    how.add_argument("--play", action="store_true", help="selbst spielen, dabei wird gelernt")
    how.add_argument("--translate", action="store_true", help="nicht spielen, nur uebersetzen, was schon bekannt ist")
    p.add_argument("--input", type=Path, action="append", default=[], help="Eingabeskript; ohne --play und --input spielt der Zufall")
    p.add_argument("--frames", type=int, default=5000)
    p = add("bundle", cmd_bundle, "alles in eine Programmdatei packen")
    p.add_argument("--learned", type=Path, required=True, help="Ordner von 'port'")
    p.add_argument("-o", type=Path, required=True)
    p.add_argument("--profile", type=Path, help="eigenes Profil; sonst das mitgelieferte zum Spiel")
    p.add_argument("--pack", type=Path, help="Grafikpaket")
    p.add_argument("--demo", type=Path, help="Eingabeskript fuer die Vorfuehrung hinter dem Startmenue")
    p.add_argument("--target", choices=sorted(targets.TARGETS), help="fuer ein anderes Geraet: pi (Raspberry Pi, 32 Bit), rg350 (RG350M, OpenDingux), switch (Homebrew)")
    p.add_argument("--optionen", nargs=argparse.REMAINDER, default=[], help="Startoptionen fuer das Programm (als Letztes)")
    a = ap.parse_args(argv)
    try:
        return a.run(a) or 0
    except (ImportError, pack.PackError, rom.RomError, port.PortError, targets.TargetError, decompile.GhidraError, OSError, ValueError) as e:
        print(f"Fehler: {e}", file=sys.stderr)
        return 1
    except BrokenPipeError:
        return 0

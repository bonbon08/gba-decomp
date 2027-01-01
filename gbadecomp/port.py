"""Baut aus einem Modul ein Linux-Programm: messen, uebersetzen, neu bauen."""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import subprocess
import tarfile
import tempfile
import threading
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import explore, recomp, targets
from .rom import Rom

RUNTIME = Path(__file__).parent / "runtime"
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "gbadecomp"
SOURCES = ["cpu.c", "bus.c", "io.c", "bios.c", "save.c", "ppu.c", "apu.c", "recomp.c", "jit.c", "state.c", "script.c", "video.c", "window.c", "record.c", "record_game.c", "film.c", "perf.c", "gpu.c", "depth.c", "cube.c", "main.c",
           "pack.c", "profile.c", "mods.c", "saves.c", "zip.c", "learn.c", "net.c", "input.c", "menu.c", "link.c", "platform.c", "oldsdl.c"]
TRANSLATOR = ["__init__.py", "nachbau.py", "arm.py", "explore.py", "recomp.py"]     # traegt jedes Programm in sich, siehe nachbau.py
HEADERS = ("gba.h", "cpu.h", "translated.h", "recomp.h")
PROFILES = Path(__file__).parent / "profiles"
DEMOS = Path(__file__).parent / "demos"
JOBS = max(1, (os.cpu_count() or 2) - 1)


class PortError(Exception):
    pass


def safe(name: str) -> str:
    return re.sub(r"[^\w.+-]+", "_", name).strip("._") or "spiel"


def _tool(*names: str) -> str:
    for n in names:
        if p := shutil.which(n):
            return p
    raise PortError(f"{names[0]} fehlt")


def _write(path: Path, text: str) -> None:
    """Schreibt in einem Zug, damit gleichzeitige Laeufe nie halbe Dateien sehen"""
    tmp = path.with_name(f"{path.name}.{os.getpid()}.{threading.get_ident()}")
    tmp.write_text(text)
    tmp.replace(path)


def compile_all(units: dict[str, str], flags: list[str], jobs: int | None = None, tools: list[str] | None = None) -> list[Path]:
    """Uebersetzt C-Quellen parallel; unveraenderte Dateien kommen aus dem Cache."""
    cc, quick = _tool("gcc", "clang"), _tool("clang", "gcc")    # clang ist beim erzeugten Code rund ein Drittel schneller
    cc, quick = ([cc], [quick]) if not tools else (tools, tools)
    CACHE.mkdir(parents=True, exist_ok=True)
    common = "".join(p.read_text() for p in sorted(RUNTIME.glob("*.h")))
    for_code = "".join((RUNTIME / n).read_text() for n in HEADERS)

    def one(item: tuple[str, str]) -> Path:
        name, text = item
        code = name.startswith("code")
        opt = ["-O1"] if code else ["-O3"]
        key = hashlib.sha256("\0".join([*(quick if code else cc), *(() if code and not tools else flags), *opt, for_code if code else common, text]).encode()).hexdigest()[:24]
        obj = CACHE / f"{key}.o"
        if not obj.exists():
            tmp = CACHE / f"{key}.{os.getpid()}.{threading.get_ident()}.o"
            r = subprocess.run([*(quick if code else cc), *opt, "-w", *flags, f"-I{RUNTIME}", "-xc", "-", "-c", "-o", str(tmp)], input=text, text=True, capture_output=True, cwd=RUNTIME)     # sonst gewinnt ein cpu.h im aktuellen Ordner
            if r.returncode:
                raise PortError(f"{name}: {r.stderr[:3000]}")
            tmp.replace(obj)
        os.utime(obj)
        return obj

    with ThreadPoolExecutor(jobs or JOBS) as pool:
        return list(pool.map(one, units.items()))


def _embed_source(files: dict[str, Path], args: list[str], ids: dict[str, str]) -> str:
    """C-Datei mit eingebauten Dateien (.incbin) und Startoptionen, dazu die Werkzeuge zum Weiterlernen."""
    def text(s: str) -> str:
        return '"' + "".join(chr(b) if 32 <= b < 127 and b not in b'"\\\\?' else f"\\{b:03o}" for b in s.encode()) + '"'

    out = ['#include "recomp.h"']

    def table(kind: str, items: dict[str, Path]) -> None:
        rows = []
        for i, (name, path) in enumerate(items.items()):
            real = str(path.resolve())
            if any(c in real for c in '"\\\n'):
                raise PortError(f"Pfad mit Sonderzeichen: {real}")
            out.append(f"/* {hashlib.sha256(path.read_bytes()).hexdigest()} */")   # Inhalt gehoert zum Cache-Schluessel
            asm = f'.section .rodata\n.balign 16\n{kind}{i}:\n.incbin "{real}"\n{kind}{i}_end:\n.byte 0\n.previous\n'
            out.append(f"__asm__({text(asm)}); extern const u8 {kind}{i}[], {kind}{i}_end[];")
            rows.append(f"{{{text(name)}, {kind}{i}, {kind}{i}_end}}, ")
        out.append(f"const Embedded {kind}[] = {{{''.join(rows)}{{0, 0, 0}}}};")
    table("embedded", files)
    table("tools", {f"gbadecomp/{n}": RUNTIME.parent / n for n in TRANSLATOR} | {n: RUNTIME / n for n in HEADERS})
    out.append(f"const char *const embedded_args[] = {{{''.join(text(a) + ', ' for a in args)}0}};")
    out += [f"const unsigned long long {name} = 0x{value}ull;" for name, value in ids.items()]
    return "\n".join(out) + "\n"


SDL_VERSION = "2.32.10"
SDL_SHA256 = "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165"


def static_sdl(log=print) -> Path:
    """Baut SDL2 einmalig als statische Bibliothek in den Cache und liefert dessen sdl2-config."""
    root = CACHE / f"sdl2-{SDL_VERSION}"
    config = root / "bin" / "sdl2-config"
    if config.exists():
        return config
    cmake = _tool("cmake")
    work = CACHE / f"sdl2-bau.{os.getpid()}"
    work.mkdir(parents=True)
    try:
        log(f"Lade und baue SDL {SDL_VERSION} (nur beim ersten Mal) ...")
        url = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL2-{SDL_VERSION}.tar.gz"
        try:
            with urllib.request.urlopen(url, timeout=60) as r:
                data = r.read()
        except OSError as e:
            raise PortError(f"SDL nicht ladbar: {e}") from e
        if hashlib.sha256(data).hexdigest() != SDL_SHA256:
            raise PortError("SDL-Archiv hat die falsche Pruefsumme")
        (work / "sdl.tar.gz").write_bytes(data)
        with tarfile.open(work / "sdl.tar.gz") as t:
            t.extractall(work, filter="data")
        for cmd in ([cmake, "-S", str(work / f"SDL2-{SDL_VERSION}"), "-B", str(work / "b"), "-DCMAKE_BUILD_TYPE=Release",
                     "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON", "-DSDL_TEST=OFF", f"-DCMAKE_INSTALL_PREFIX={root}"],
                    [cmake, "--build", str(work / "b"), "-j", str(JOBS)],
                    [cmake, "--install", str(work / "b")]):
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode:
                raise PortError(f"SDL-Bau: {(r.stdout + r.stderr)[-3000:]}")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return config


def learned_entries(folder: Path) -> set[int]:
    out = set()
    for p in folder.glob("*.txt"):
        for line in p.read_text().splitlines():
            a, _, t = line.partition(" ")
            out.add(int(a, 16) | int(t))
    return out


def translate(rom: Rom, learn: Path, log=print) -> recomp.Translator:
    tr = recomp.Translator()
    found = explore.explore_rom(rom.data[:rom.used + 3 & ~3], learned_entries(learn), log)
    tr.add(found)
    n = tr.count
    images = [i for p in sorted(learn.glob("*.ram")) for i in explore.read_images(p)]
    layers = explore.explore_ram(images)
    for lay in layers:
        tr.add(lay)
    log(f"{n} Befehle im Modul und {tr.count - n} im Arbeitsspeicher ({len(layers)} Fassungen) in {len(tr.chunks)} C-Funktionen")
    return tr


def build(exe: Path, tr: recomp.Translator | None = None, embed: tuple[dict[str, Path], list[str]] | None = None, sdl_config: Path | None = None,
          target: targets.Target | None = None, title: str = "") -> None:
    tr = tr or recomp.Translator()
    sdl = [] if target else subprocess.run([str(sdl_config), "--cflags", "--static-libs"] if sdl_config else [_tool("sdl2-config"), "--cflags", "--libs"],
                         capture_output=True, text=True, check=True).stdout.split()
    code = tr.units()
    units = code | {n: (RUNTIME / n).read_text() for n in SOURCES}
    common = "".join(q.read_text() for q in sorted(RUNTIME.glob("*.[ch]")))
    ids = {"runtime_id": hashlib.sha256(common.encode()).hexdigest()[:16],
           "build_id": hashlib.sha256("\0".join([*code.values(), *((RUNTIME / h).read_text() for h in HEADERS)]).encode()).hexdigest()[:16]}
    units["embed.c"] = _embed_source(*(embed or ({}, [])), ids)
    exe.parent.mkdir(parents=True, exist_ok=True)
    if embed is None and tr.chunks:
        src = exe.parent / "src"
        src.mkdir(exist_ok=True)
        for old in src.glob("code*.c"):
            old.unlink()
        for name, text in code.items():
            (src / name).write_text(text)
    objs = compile_all(units, target.cflags if target else [f for f in sdl if f[:2] in ("-I", "-D")], tools=target.cc if target else None)
    tmp = exe.with_name(f".{exe.name}.{os.getpid()}")       # ein laufendes Spiel nicht ueberschreiben
    if target:
        learns = "-DNO_LEARN=1" not in target.cflags
        r = subprocess.run([*target.cc, "-s", *(["-rdynamic"] if learns else []), "-o", str(tmp), *map(str, objs), *target.libs], capture_output=True, text=True,
                           env={**os.environ, **target.env})
        if r.returncode:
            raise PortError(f"{target.name}: {r.stderr[-3000:]}")
        target.finish(tmp, exe, title or exe.stem)
        return
    r = subprocess.run([_tool("gcc", "clang"), *(["-s"] if embed else []), "-rdynamic", "-o", str(tmp), *map(str, objs),
                        *[f for f in sdl if f[:2] not in ("-I", "-D")], "-lm", "-lpthread", "-ldl"], capture_output=True, text=True)
    if r.returncode:
        raise PortError(r.stderr[-3000:])
    tmp.replace(exe)


def port(rom: Rom, out: Path, inputs: list[Path], frames: int, play: bool, args: list[str] = [], seeds: int = 3, log=print, measure: bool = True) -> Path:
    """Messlaeufe, danach Uebersetzung. Weitere Aufrufe ergaenzen das Gelernte. measure=False: nur uebersetzen, was schon bekannt ist"""
    learn = out / "learn"
    learn.mkdir(parents=True, exist_ok=True)
    game = out / f"{safe(rom.name)}.gba"
    if not game.exists() or game.read_bytes() != rom.data:
        game.write_bytes(rom.data)
    exe = out / safe(rom.name)
    if not measure:
        build(exe, translate(rom, learn, log))
        log("Uebersetzung fertig")
        return exe
    n = len(list(learn.glob("*.txt")))
    known = learned_entries(learn)
    build(exe, translate(rom, learn, log) if n else None)
    runs = [["--frames", str(frames), "--input", str(i.resolve())] for i in inputs]
    if play:
        runs.append([])
    elif not inputs:
        runs = [["--frames", str(frames), "--random", str(n + i + 1)] for i in range(seeds)]

    def one(item: tuple[int, list[str]]) -> tuple[int, str]:
        i, extra = item
        with tempfile.TemporaryDirectory() as tmp:             # Messlaeufe sollen echte Spielstaende weder lesen noch aendern
            r = subprocess.run([str(exe.resolve()), str(game.resolve()), *args, "--learn", str((learn / f"{i:03}.txt").resolve()), *extra], capture_output=True, text=True,
                               env={**os.environ, "XDG_DATA_HOME": tmp} if extra else None)
        return r.returncode, r.stdout + r.stderr

    with ThreadPoolExecutor(JOBS) as pool:
        for code, text in pool.map(one, enumerate(runs, n)):
            log(text.strip())
            if code not in (0, 3):
                raise PortError(f"Messlauf mit Rueckgabewert {code} beendet")
    new = len(learned_entries(learn) - known)
    log(f"{new} neue Einspruenge gelernt" if new else "Nichts Neues gelernt: Alles, was lief, war schon uebersetzt")
    build(exe, translate(rom, learn, log))
    log("Uebersetzung fertig")
    return exe


def rom_id(data: bytes) -> str:
    """Kennung wie in der Laufzeit; so heissen auch die Spielstaende."""
    h = 0xCBF29CE484222325 ^ len(data)
    for b in data[:0x100000]:
        h = (h ^ b) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def profile_for(data: bytes) -> Path | None:
    """Mitgeliefertes Profil, das dieses Modul nennt (Zeilen "id KENNUNG")"""
    want = rom_id(data)
    return next((p for p in sorted(PROFILES.glob("*.txt")) if f"id {want}" in p.read_text(encoding="utf-8").splitlines()), None)


def demo_for(data: bytes) -> Path | None:
    """Eingabeskript der Vorfuehrung hinter dem Startmenue"""
    p = DEMOS / f"{rom_id(data)}.txt"
    return p if p.is_file() else None


def demo_start(script: Path) -> int:
    """Bild, ab dem die Vorfuehrung laeuft ("BILD begin")"""
    return next((int(z.split()[0]) for z in script.read_text().splitlines() if z.split()[1:] == ["begin"]), 0)


def title(rom: Rom, profile: Path | None) -> str:
    """Name des Spiels aus dem Profil, sonst der Dateiname"""
    return next((z[5:].strip() for z in profile.read_text(encoding="utf-8").splitlines() if z.startswith("name ")), rom.name) if profile else rom.name


def bundle(rom: Rom, learned: Path, exe: Path, args: list[str], log=print, profile: Path | None = None, pack: Path | None = None, demo: Path | None = None,
           target: str | None = None) -> Path:
    """Eine einzige Programmdatei mit Modul, Profil, Grafikpaket, Vorfuehrung, Startoptionen und SDL. target: Geraet aus targets.py"""
    if not list((learned / "learn").glob("*.txt")):
        raise PortError(f"{learned}/learn enthaelt keine Messlaeufe; zuerst 'gbadecomp port' ausfuehren")
    device = targets.TARGETS[target](log) if target else None
    if device and exe.suffix != device.suffix and not exe.name.endswith(device.suffix):
        exe = exe.with_name(exe.name + device.suffix)
    profile, demo = profile or profile_for(rom.data), demo or demo_for(rom.data)
    with tempfile.TemporaryDirectory() as t:
        game = Path(t) / "spiel.gba"
        game.write_bytes(rom.data)
        inside, opts = {"@/spiel.gba": game}, ["@/spiel.gba"]
        for option, path in (("--profile", profile), ("--pack", pack), ("--demo-input", demo)):
            if path:
                inside[f"@/{option[2:]}"] = path
                opts += [option, f"@/{option[2:]}"]
        tr = translate(rom, learned / "learn", log)
        if demo and (start := demo_start(demo)):
            log(f"Vorfuehrung: spiele bis Bild {start}")
            here, state = Path(t) / "hier", Path(t) / "anfang.state"         # auch fuer andere Geraete auf diesem PC; Speicherstaende sind ueberall gleich
            build(here, tr, ({}, []))
            r = subprocess.run([str(here), str(game), "--frames", str(start), "--input", str(demo.resolve()), "--save-state", str(state)], capture_output=True, text=True,
                               env={**os.environ, "XDG_DATA_HOME": t})
            if r.returncode or not state.is_file():
                raise PortError(f"Vorfuehrung: {(r.stdout + r.stderr)[-500:]}")
            inside["@/demo-state"] = state
            opts += ["--demo-state", "@/demo-state"]
        build(exe, tr, (inside, [*opts, *args]), None if device else static_sdl(log), device, title(rom, profile))
    return exe

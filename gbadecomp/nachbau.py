"""Weiterlernen im fertigen Spiel: uebersetzt beim Start nur, was der Interpreter beim letzten Spielen noch ausfuehren musste.

Das Spiel traegt dieses Modul samt Uebersetzer in sich und ruft es mit python3 auf. Das Gelernte wird eine eigene Bibliothek
(`teil.so`), die das Programm dazulaedt. Programmdatei und Spielstaende bleiben, wie sie sind.

Ordner `gelernt/SPIEL/`:  neu/*.txt, *.ram    Mitschriften, die noch nicht eingebaut sind (*.warten: Einbau gescheitert)
                          alles.txt, .ram     alles bisher Gelernte, auch fuer spaetere Programmfassungen
                          KENNUNG/teil.so     uebersetzt fuer genau dieses Programm
"""
from __future__ import annotations

import fcntl
import os
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import explore, recomp

MOST = 64 << 20         # so gross duerfen die gesammelten Speicherabbilder werden


def say(text: str) -> None:
    print(text, flush=True)


def records(data: bytes) -> list[bytes]:
    out, pos = [], 0
    while pos + 12 <= len(data):
        size = 12 + struct.unpack_from("<I", data, pos + 8)[0]
        if pos + size > len(data):
            break
        out.append(data[pos:pos + size])
        pos += size
    return out


def compile_part(units: dict[str, str], out: Path, headers: Path) -> None:
    cc = next((p for n in ("clang", "gcc", "cc") if (p := shutil.which(n))), None)
    if not cc:
        raise RuntimeError("gcc fehlt")
    work = out.with_suffix(".bau")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir()

    def one(item: tuple[str, str]) -> str:
        name, text = item
        obj = work / f"{name}.o"
        r = subprocess.run([cc, "-O1", "-w", "-fPIC", f"-I{headers}", "-xc", "-", "-c", "-o", str(obj)], input=text, text=True, capture_output=True, cwd=headers)
        if r.returncode:
            raise RuntimeError(r.stderr[:2000])
        return str(obj)
    try:
        objs = []
        with ThreadPoolExecutor(os.cpu_count() or 1) as pool:
            for obj in pool.map(one, units.items()):
                objs.append(obj)
                say(f"Übersetze ({len(objs)} von {len(units)})")
        tmp = work / "fertig.so"
        r = subprocess.run([cc, "-shared", "-Wl,-Bsymbolic", "-o", str(tmp), *objs], text=True, capture_output=True)
        if r.returncode:
            raise RuntimeError(r.stderr[:2000])
        tmp.replace(out)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def build(root: Path, build_id: str, headers: Path) -> int:
    """Baut das Gelernte ein; liefert die Zahl der uebersetzten Befehle."""
    here, fresh = root / build_id, root / "neu"
    pending = [p for p in sorted(fresh.glob("*")) if p.suffix in (".txt", ".warten")] if fresh.is_dir() else []
    texts, rams = [root / "alles.txt", *pending], [root / "alles.ram", *(p.with_suffix(".ram") for p in pending)]
    old = set((root / "alles.txt").read_text().splitlines()) if texts[0].exists() else set()
    lines = set().union(*(p.read_text().splitlines() for p in texts if p.exists()))
    images = list(dict.fromkeys(r for p in rams if p.exists() for r in records(p.read_bytes())))
    n_old = len(records(rams[0].read_bytes())) if rams[0].exists() else 0

    def keep() -> None:
        for name, data in (("alles.txt", "".join(f"{z}\n" for z in sorted(lines)).encode()), ("alles.ram", b"".join(images))):
            tmp = root / f"{name}.neu"
            tmp.write_bytes(data)
            tmp.replace(root / name)
        (here / "geprueft").touch()
        for p in pending:
            p.unlink(missing_ok=True)
            p.with_suffix(".ram").unlink(missing_ok=True)

    module = here / "modul.bin"
    data = module.read_bytes()
    module.unlink()
    while sum(map(len, images)) > MOST:
        images.pop(0)
    part = here / "teil.so"
    if lines == old and len(images) == n_old and part.exists():
        keep()
        return 0
    say("Suche zugehörigen Code")
    raw = (here / "basis.bin").read_bytes()
    have = set(struct.unpack(f"<{len(raw) // 4}I", raw))
    starts = {int(a, 16) | int(t) for a, _, t in (z.partition(" ") for z in lines)} - have
    tr = recomp.Translator()
    if starts:
        found = explore.Found(explore.Memory(explore.ROM, data + bytes(-len(data) & 3)))
        found.leaders |= starts
        work = set(starts)
        while work:                                     # was das Programm schon enthaelt, wird dort aufgerufen und nicht wiederholt
            found.functions |= work
            work = explore.follow(found, sorted(work), stop=have) - found.functions - have
        tr.add(found)
    if images:
        (here / "abbild.tmp").write_bytes(b"".join(images))
        for layer in explore.explore_ram(explore.read_images(here / "abbild.tmp")):
            tr.add(layer)
        (here / "abbild.tmp").unlink()
    if tr.chunks:
        compile_part(tr.units(), part, headers)
    keep()
    return tr.count


def main(root: str, build_id: str, headers: str) -> int:
    folder = Path(root)
    with (folder / "sperre").open("w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            say("Ein anderes Fenster baut gerade")
            return 0
        try:
            say(f"{build(folder, build_id, Path(headers))} Befehle eingebaut")
            return 0
        except Exception as e:                           # nicht bei jedem Start erneut scheitern, erst wieder mit Neuem
            for p in (folder / "neu").glob("*.txt"):
                p.replace(p.with_suffix(".warten"))
            (folder / build_id / "geprueft").touch()
            print(f"{type(e).__name__}: {e}", file=sys.stderr)
            say("Einbauen ging nicht: " + (str(e).splitlines() or ["?"])[0][:80])
            return 1

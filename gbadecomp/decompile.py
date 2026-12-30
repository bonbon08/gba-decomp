"""Pseudo-C ueber Ghidra (ohne Oberflaeche)"""
from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
from pathlib import Path

from .disasm import REGS
from .explore import Found, step


class GhidraError(Exception):
    pass


def find_ghidra(explicit: Path | None = None) -> Path:
    here = Path(__file__).resolve().parent.parent / ".tools"
    places = [explicit] if explicit else [os.environ.get("GHIDRA_INSTALL_DIR"), *sorted(here.glob("ghidra_*"), reverse=True), "/opt/ghidra"]
    for c in places:
        if c and (Path(c) / "support" / "analyzeHeadless").is_file():
            return Path(c)
    exe = shutil.which("analyzeHeadless")
    if exe and not explicit:
        return Path(exe).resolve().parent.parent
    raise GhidraError("Ghidra nicht gefunden. Mit --ghidra oder GHIDRA_INSTALL_DIR angeben.")


def decompile(f: Found, out: Path, ghidra: Path, want: set[int] | None = None) -> str:
    funcs = sorted(f.functions)
    chosen = [k for k in funcs if want is None or k & ~1 in want]
    if not chosen:
        raise GhidraError("Unter diesen Adressen beginnt keine gefundene Funktion")
    if want is not None:                                        # nur die gewuenschten und was sie aufrufen, das geht viel schneller
        near = set(chosen)
        for k in chosen:
            end = next((x for x in funcs if x > k), 1 << 32)
            near |= {to | k & 1 for x in f.insns if k <= x < end for kind, to, _ in (step(f.mem, x),) if kind in "LK" and to | k & 1 in f.functions}
        funcs = sorted(near)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="gbadecomp-") as t:
        tmp = Path(t)
        (tmp / "spiel.bin").write_bytes(f.mem.data)
        (tmp / "alle.txt").write_text("\n".join(f"{k:x}" for k in funcs))
        (tmp / "wahl.txt").write_text("\n".join(f"{k:x}" for k in chosen))
        (tmp / "reg.txt").write_text("\n".join(f"{0x04000000 + a:x} REG_{n}" for a, n in REGS.items()))
        scripts = tmp / "scripts"                               # kopieren, damit Ghidra nichts im Paketordner ablegt
        scripts.mkdir()
        shutil.copy(Path(__file__).parent / "ghidra" / "GbaDecompile.java", scripts)
        cmd = [str(ghidra / "support" / "analyzeHeadless"), str(tmp), "gba", "-import", str(tmp / "spiel.bin"), "-loader", "BinaryLoader", "-loader-baseAddr", "08000000",
               "-processor", "ARM:LE:32:v4t", "-noanalysis", "-scriptPath", str(scripts), "-postScript", "GbaDecompile.java",
               str(tmp / "alle.txt"), str(tmp / "wahl.txt"), str(out.resolve()), str(tmp / "reg.txt")]
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        text = r.stdout + r.stderr
        for line in text.splitlines():
            if "GBADECOMP " in line:
                return line[line.index("GBADECOMP ") + 10:].split(" (Ghidra")[0]
        raise GhidraError("Ghidra lieferte kein Ergebnis:\n" + "\n".join(text.splitlines()[-25:]))

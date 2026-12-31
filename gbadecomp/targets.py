"""Zielgeraete ausser dem eigenen PC: Raspberry Pi (32 Bit), RG350M und Nintendo Switch (Homebrew). Werkzeuge landen im Cache."""
from __future__ import annotations

import hashlib
import io
import lzma
import os
import re
import shutil
import subprocess
import tarfile
import urllib.request
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "gbadecomp" / "geraete"
RASPBIAN = "https://ftp.halifax.rwth-aachen.de/raspbian/raspbian"
RASPBIAN_PACKAGES = ["libc6", "libc6-dev", "linux-libc-dev", "libgcc-10-dev", "libgcc-s1", "libsdl2-2.0-0", "libsdl2-dev"]
RG350_URL = "https://github.com/OpenDingux/buildroot/releases/download/od-2022.09.22/opendingux-gcw0-toolchain.2022-09-22.tar.xz"
RG350_SHA256 = "25eb241e7088d93656d2aa42f57ba288849aa57415e0067428e8260283209c26"
SWITCH_IMAGE = "devkitpro/devkita64"
SWITCH_PARTS = ["devkitA64", "libnx", "tools", "portlibs/switch"]


class TargetError(Exception):
    pass


@dataclass
class Target:
    name: str
    suffix: str                                              # Endung der fertigen Datei
    cc: list[str]
    cflags: list[str]
    libs: list[str]
    finish: Callable[[Path, Path, str], None] = field(default=lambda elf, out, title: elf.replace(out))
    env: dict[str, str] = field(default_factory=dict)        # zusaetzliche Umgebung beim Linken


def _need(tool: str, package: str) -> str:
    if p := shutil.which(tool):
        return p
    raise TargetError(f"{tool} fehlt (Paket {package})")


def _run(cmd: list[str], what: str) -> str:
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise TargetError(f"{what}: {(r.stdout + r.stderr)[-2000:]}")
    return r.stdout


def _load(url: str, sha256: str) -> bytes:
    try:
        with urllib.request.urlopen(url, timeout=60) as r:
            data = r.read()
    except OSError as e:
        raise TargetError(f"{url} nicht ladbar: {e}") from e
    if sha256 and hashlib.sha256(data).hexdigest() != sha256:
        raise TargetError(f"{url} hat die falsche Pruefsumme")
    return data


def _once(root: Path, make: Callable[[Path], None]) -> Path:
    """Legt einen Werkzeugordner vollstaendig an oder gar nicht."""
    if not root.is_dir():
        tmp = root.with_name(f"{root.name}.{os.getpid()}")
        try:
            tmp.mkdir(parents=True)
            make(tmp)
            tmp.replace(root)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    return root


# -- Raspberry Pi -----------------------------------------------------------
def deb_files(deb: bytes) -> bytes:
    """data.tar aus einem Debian-Paket (ar-Archiv)."""
    if deb[:8] != b"!<arch>\n":
        raise TargetError("kein Debian-Paket")
    at = 8
    while at + 60 <= len(deb):
        name, size = deb[at:at + 16].decode("ascii", "replace").strip().rstrip("/"), int(deb[at + 48:at + 58])
        if name.startswith("data.tar"):
            data = deb[at + 60:at + 60 + size]
            return lzma.decompress(data) if name.endswith(".xz") else data
        at += 60 + size + (size & 1)
    raise TargetError("Debian-Paket ohne Dateien")


def unpack_sysroot(tar: bytes, root: Path) -> None:
    """Verweise mit absolutem Ziel zeigen danach in den Ordner statt ins eigene System."""
    def inside(m: tarfile.TarInfo, dest: str) -> tarfile.TarInfo | None:
        if m.issym() and m.linkname.startswith("/"):
            m = m.replace(linkname=os.path.relpath(m.linkname, "/" + os.path.dirname(m.name.lstrip("./"))), deep=False)
        return tarfile.data_filter(m, dest)
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        t.extractall(root, filter=inside)


def pi(log=print) -> Target:
    def make(root: Path) -> None:
        log("Lade die Bibliotheken von Raspberry Pi OS (nur beim ersten Mal) ...")
        index = {}
        for p in lzma.decompress(_load(f"{RASPBIAN}/dists/bullseye/main/binary-armhf/Packages.xz", "")).decode().split("\n\n"):
            row = dict(re.findall(r"^(Package|Filename|SHA256): (\S+)$", p, re.M))
            if row.get("Package") in RASPBIAN_PACKAGES:
                index[row["Package"]] = row
        for n in RASPBIAN_PACKAGES:
            if n not in index:
                raise TargetError(f"Paket {n} fehlt im Verzeichnis")
            unpack_sysroot(deb_files(_load(f"{RASPBIAN}/{index[n]['Filename']}", index[n]["SHA256"])), root)
    root = _once(CACHE / "raspbian-bullseye", make)
    clang = _need("clang", "clang")
    _need("ld.lld", "lld")
    lib = "arm-linux-gnueabihf"
    base = ["--target=armv6-linux-gnueabihf", "-mcpu=arm1176jzf-s", "-mfpu=vfp", "-mfloat-abi=hard", "-marm", f"--sysroot={root}"]       # laeuft vom ersten Pi an
    gcc = root / "usr/lib/gcc" / lib / "10"
    return Target("pi", "_pi", [clang, *base], [f"-I{root}/usr/include/{lib}", f"-I{root}/usr/include/SDL2", "-D_REENTRANT"],
                  ["-fuse-ld=lld", f"-B{gcc}", f"-L{gcc}", f"-B{root}/usr/lib/{lib}", f"-L{root}/usr/lib/{lib}", f"-L{root}/lib/{lib}", "-Wl,--allow-shlib-undefined",
                   "-lSDL2", "-lm", "-lpthread", "-ldl"])


# -- RG350M (OpenDingux) ----------------------------------------------------
def _opk(elf: Path, out: Path, title: str) -> None:
    box = elf.with_name(elf.name + ".opk")
    shutil.rmtree(box, ignore_errors=True)
    box.mkdir()
    try:
        shutil.copy(elf, box / "spiel")
        (box / "spiel").chmod(0o755)
        (box / "icon.png").write_bytes(icon_png(32))
        (box / "default.gcw0.desktop").write_text(f"[Desktop Entry]\nType=Application\nName={title}\nComment=gbadecomp\nExec=spiel\nIcon=icon\nTerminal=false\nCategories=games;\nX-OD-NeedsDownscaling=false\n")
        tmp = box.with_suffix(".sqfs")
        tmp.unlink(missing_ok=True)
        _run([_need("mksquashfs", "squashfs-tools"), str(box), str(tmp), "-all-root", "-noappend", "-no-xattrs", "-no-exports", "-comp", "gzip", "-quiet"], "OPK")
        tmp.replace(out)
    finally:
        shutil.rmtree(box, ignore_errors=True)
        elf.unlink(missing_ok=True)


def rg350(log=print) -> Target:
    def make(root: Path) -> None:
        log("Lade die Werkzeuge von OpenDingux, 160 MB (nur beim ersten Mal) ...")
        with tarfile.open(fileobj=io.BytesIO(_load(RG350_URL, RG350_SHA256))) as t:
            t.extractall(root, filter="tar")
    root = _once(CACHE / "opendingux-2022", make) / "gcw0-toolchain"
    cc = next((root / "bin").glob("mipsel-*-gcc"), None)
    if not cc:
        raise TargetError("OpenDingux-Werkzeuge unvollstaendig")
    sysroot = _run([str(cc), "-print-sysroot"], "OpenDingux").strip()
    return Target("rg350", ".opk", [str(cc)], [f"-I{sysroot}/usr/include/SDL2", "-D_REENTRANT", "-DHANDHELD=1", "-DNO_LEARN=1", "-mips32r2"],
                  ["-lSDL2", "-lm", "-lpthread", "-ldl"], _opk)


# -- Nintendo Switch --------------------------------------------------------
def _switch_root(log) -> Path:
    have = Path(os.environ.get("DEVKITPRO", "/opt/devkitpro"))
    if (have / "portlibs/switch/lib/libSDL2.a").is_file() and (have / "devkitA64/bin/aarch64-none-elf-gcc").is_file():
        return have

    def make(root: Path) -> None:
        docker = shutil.which("docker") or shutil.which("podman")
        if not docker:
            raise TargetError("devkitPro mit SDL2 fehlt: dkp-pacman -S switch-dev switch-sdl2, oder Docker installieren")
        log(f"Hole devkitA64 und SDL2 aus dem Docker-Abbild {SWITCH_IMAGE} (nur beim ersten Mal) ...")
        box = _run([docker, "create", "--network", "none", SWITCH_IMAGE], "Docker").strip().splitlines()[-1]
        try:
            for part in SWITCH_PARTS:
                (root / part).parent.mkdir(parents=True, exist_ok=True)
                _run([docker, "cp", f"{box}:/opt/devkitpro/{part}", str((root / part).parent)], "Docker")
        finally:
            subprocess.run([docker, "rm", box], capture_output=True)
    return _once(CACHE / "devkitpro", make)


def switch(log=print) -> Target:
    root = _switch_root(log)
    nx, libs = root / "libnx", root / "portlibs/switch"
    arch = ["-march=armv8-a+crc+crypto", "-mtune=cortex-a57", "-mtp=soft", "-ftls-model=local-exec", "-fPIE"]

    def finish(elf: Path, out: Path, title: str) -> None:
        nacp = elf.with_suffix(".nacp")
        try:
            _run([str(root / "tools/bin/nacptool"), "--create", title, "gbadecomp", "1.0", str(nacp)], "nacptool")
            _run([str(root / "tools/bin/elf2nro"), str(elf), str(out), f"--icon={nx / 'default_icon.jpg'}", f"--nacp={nacp}"], "elf2nro")
        finally:
            nacp.unlink(missing_ok=True)
            elf.unlink(missing_ok=True)
    return Target("switch", ".nro", [str(root / "devkitA64/bin/aarch64-none-elf-gcc")],
                  [*arch, "-D__SWITCH__", "-DNO_LEARN=1", f"-I{nx}/include", f"-I{libs}/include", f"-I{libs}/include/SDL2"],
                  [*arch, f"-specs={nx}/switch.specs", f"-L{libs}/lib", f"-L{nx}/lib", "-lSDL2", "-lEGL", "-lglapi", "-ldrm_nouveau", "-lstdc++", "-lnx", "-lm", "-lpthread"], finish,
                  {"DEVKITPRO": str(root)})                  # switch.specs sucht darueber switch.ld


TARGETS: dict[str, Callable[..., Target]] = {"pi": pi, "rg350": rg350, "switch": switch}


def icon_png(size: int) -> bytes:
    """Lila Handgeraet mit gruenem Bild, selbst gezeichnet."""
    import struct
    import zlib
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            u, v = (x + .5) / size * 2 - 1, (y + .5) / size * 2 - 1
            if abs(u) < .5 and abs(v) < .4:
                rows += b"\x90\xc8\x50\xff" if (int((u + 1) * 6) + int((v + 1) * 6)) & 1 else b"\xa8\xe0\x68\xff"
            elif abs(u) < .62 and abs(v) < .5:
                rows += b"\x20\x20\x30\xff"
            elif (abs(u) / .97) ** 4 + (abs(v) / .7) ** 4 < 1:
                rows += b"\xe8\xe0\xf0\xff" if abs(u) > .7 and abs(v) < .12 else b"\x60\x50\xb0\xff"
            else:
                rows += b"\0\0\0\0"

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b"")

"""Andere Geraete. Gebaut wird nur, wenn die Werkzeuge schon im Cache liegen; Pi und RG350M laufen dann unter QEMU."""
import io
import os
import re
import shutil
import subprocess
import tarfile

import pytest

from gbadecomp import port, targets
from test_runtime import busy, cpu_program, module

HERE = {"pi": targets.CACHE / "raspbian-bullseye", "rg350": targets.CACHE / "opendingux-2022", "switch": targets.CACHE / "devkitpro"}
ready = lambda name: pytest.param(name, marks=pytest.mark.skipif(not HERE[name].is_dir(), reason=f"Werkzeuge fuer {name} fehlen"))


def ar(name: str, data: bytes) -> bytes:
    return b"!<arch>\n" + f"{name:<16}{0:<12}{0:<6}{0:<6}{100644:<8}{len(data):<10}`\n".encode() + data


def test_debian_package_stays_in_its_folder(tmp_path):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w") as t:
        for name, link in (("./usr/lib/libm.so", "/lib/libm.so.6"), ("./lib/libm.so.6", None)):
            m = tarfile.TarInfo(name)
            if link:
                m.type, m.linkname = tarfile.SYMTYPE, link
                t.addfile(m)
            else:
                m.size = 2
                t.addfile(m, io.BytesIO(b"ok"))
    data = targets.deb_files(ar("data.tar", raw.getvalue()))
    targets.unpack_sysroot(data, tmp_path / "r")
    assert os.readlink(tmp_path / "r/usr/lib/libm.so") == "../../lib/libm.so.6" and (tmp_path / "r/usr/lib/libm.so").read_bytes() == b"ok"
    bad = io.BytesIO()
    with tarfile.open(fileobj=bad, mode="w") as t:
        t.addfile(tarfile.TarInfo("../raus"))
    with pytest.raises(tarfile.FilterError):
        targets.unpack_sysroot(bad.getvalue(), tmp_path / "s")
    with pytest.raises(targets.TargetError):
        targets.deb_files(b"kein Paket")


def test_tool_folder_is_complete_or_absent(tmp_path):
    def broken(root):
        (root / "halb").write_text("x")
        raise targets.TargetError("Netz weg")
    with pytest.raises(targets.TargetError):
        targets._once(tmp_path / "w", broken)
    assert not list(tmp_path.iterdir())
    assert (targets._once(tmp_path / "w", lambda r: (r / "da").write_text("x")) / "da").exists()


def test_icon_is_a_png():
    d = targets.icon_png(32)
    assert d.startswith(b"\x89PNG") and d.endswith(b"IEND\xaeB`\x82")


@pytest.fixture(scope="module", params=[ready("pi"), ready("rg350")])
def device(request, tmp_path_factory):
    """Interpreter-Fassung fuer das Geraet, als blosses Programm mit seinem QEMU-Aufruf."""
    t = targets.TARGETS[request.param]()
    t.finish = lambda elf, out, title: elf.replace(out)
    exe = tmp_path_factory.mktemp(request.param) / "spiel"
    port.build(exe, None, ({}, []), None, t)
    if request.param == "pi":
        qemu, root = shutil.which("qemu-arm"), HERE["pi"]
    else:
        qemu, root = shutil.which("qemu-mipsel"), HERE["rg350"] / "gcw0-toolchain/mipsel-gcw0-linux-uclibc/sysroot"
    if not qemu:
        pytest.skip("QEMU fehlt")
    stub = exe.with_name("ohne_sdl")                         # im Messlauf wird SDL nie aufgerufen; dessen Abhaengigkeiten fehlen im Pi-Ordner
    return request.param, [qemu, *(["-cpu", "XBurstR2"] if request.param == "rg350" else []), "-L", str(root), *(["-E", f"LD_LIBRARY_PATH={_stub(t, stub)}"] if request.param == "pi" else [])], exe


def _stub(t, folder):
    folder.mkdir()
    names = re.findall(r"\bSDL_\w+", (targets.CACHE / "raspbian-bullseye/usr/include/SDL2/SDL_test.h").read_text())
    src = "\n".join(f"void {n}(void){{}}" for n in dict.fromkeys([*names, *_sdl_calls()]))
    subprocess.run([*t.cc, "-w", "-shared", "-fPIC", "-nostdlib", "-fuse-ld=lld", "-Wl,-soname,libSDL2-2.0.so.0", "-xc", "-", "-o", str(folder / "libSDL2-2.0.so.0")], input=src, text=True, check=True)
    return folder


def _sdl_calls():
    return {n for f in port.RUNTIME.glob("*.c") for n in re.findall(r"\b(SDL_[A-Z]\w+)\s*\(", f.read_text()) if not n.isupper()}


def test_same_result_and_same_saves_as_on_the_pc(device, tmp_path):
    name, run, exe = device
    here = tmp_path / "hier"
    port.build(here)
    disk, env = module(tmp_path, busy()), {**os.environ, "XDG_DATA_HOME": str(tmp_path / "d")}

    def play(cmd, *args):
        r = subprocess.run([*map(str, cmd), str(disk), *map(str, args)], capture_output=True, text=True, env=env)
        assert r.returncode == 0, r.stdout + r.stderr
        return re.findall(r"^\d+ \w{16}$", r.stdout, re.M)
    a = play([here], "--frames", 40, "--hash", 10, "--dump", tmp_path / "a", "--save-state", tmp_path / "sa")
    b = play([*run, exe], "--frames", 40, "--hash", 10, "--dump", tmp_path / "b", "--save-state", tmp_path / "sb")
    assert len(a) == 4 and a == b and (tmp_path / "a").read_bytes() == (tmp_path / "b").read_bytes()
    play([*run, exe], "--frames", 9, "--load-state", tmp_path / "sa", "--dump", tmp_path / "b")     # Stand vom PC geht auf dem Geraet weiter
    play([here], "--frames", 9, "--load-state", tmp_path / "sb", "--dump", tmp_path / "a")          # und umgekehrt
    assert (tmp_path / "a").read_bytes() == (tmp_path / "b").read_bytes()
    (tmp_path / "s.txt").write_text("5 a\n12 left\n20\n")                   # Aufzeichnung vom PC laeuft auf dem Geraet und umgekehrt
    play([here], "--frames", 600, "--input", tmp_path / "s.txt", "--capture", tmp_path / "ra", "--dump", tmp_path / "a")
    play([*run, exe], "--frames", 9999, "--replay", tmp_path / "ra", "--dump", tmp_path / "b")
    assert (tmp_path / "a").read_bytes() == (tmp_path / "b").read_bytes()
    play([*run, exe], "--frames", 600, "--input", tmp_path / "s.txt", "--capture", tmp_path / "rb")
    play([here], "--frames", 9999, "--replay", tmp_path / "rb")


def test_translating_on_the_device_changes_nothing(device, tmp_path):
    """RG350M: Maschinencode, der beim Spielen entsteht, gegen den Interpreter"""
    name, run, exe = device
    if name != "rg350":
        pytest.skip("nur auf dem RG350M")

    def play(p, *args):
        r = subprocess.run([*map(str, run), str(exe), str(p), *map(str, args)], capture_output=True, text=True, env={**os.environ, "XDG_DATA_HOME": str(tmp_path / "d")})
        assert r.returncode == 0, r.stdout + r.stderr
        return re.findall(r"^\d+ \w{16}$", r.stdout, re.M), int((re.search(r"uebersetzt: (\d+)", r.stdout) or [0, 0])[1])
    for a in (busy(), *(cpu_program(seed) for seed in range(3))):
        p = module(tmp_path, a)
        fast, _ = play(p, "--frames", 60, "--hash", 1, "--jit")
        slow, none = play(p, "--frames", 60, "--hash", 1, "--interp")
        assert len(slow) == 60 and fast == slow and not none
    assert play(module(tmp_path, busy()), "--frames", 60, "--jit")[1] > 5


@pytest.mark.parametrize("name", [ready("rg350"), ready("switch")])
def test_package_for_the_device(name, tmp_path, monkeypatch):
    monkeypatch.delenv("DEVKITPRO", raising=False)           # ohne eingerichtetes devkitPro, nur mit dem Cache
    if name == "rg350" and not shutil.which("mksquashfs"):
        pytest.skip("mksquashfs fehlt")
    t = targets.TARGETS[name]()
    out = tmp_path / f"Spiel{t.suffix}"
    port.build(out, None, ({}, []), None, t, "Testspiel")
    d = out.read_bytes()
    assert [p.name for p in tmp_path.iterdir()] == [out.name]
    if name == "switch":
        assert d[16:20] == b"NRO0" and "Testspiel".encode() in d
    else:
        assert d[:4] == b"hsqs"
        text = subprocess.run(["unsquashfs", "-cat", str(out), "default.gcw0.desktop"], capture_output=True, text=True).stdout
        assert "Name=Testspiel" in text and "Exec=spiel" in text

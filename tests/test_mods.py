"""Mods, Umzug von Spielstaenden, Profile, Grafikpakete und die Zusammenstellung von Programmen"""
import io
import struct
import zipfile

import pytest
from mk import Asm
from PIL import Image

from gbadecomp import cli, pack, port, viewer

EWRAM = 0x21000 - 0x400


def program(value=0x11):
    """Zaehlt ab 02000000 und schreibt einen Wert nach 02000300"""
    a = Asm()
    a.to_thumb().const(6, 0x02000000).const(5, 0x02000300)
    a.mark("loop").t(0x6830, 0x3001, 0x6030, 0x2000 | value, 0x7028).branch("loop")
    return a.rom() + b"\0" * 64


@pytest.fixture
def game(tmp_path):
    p = tmp_path / "spiel.gba"
    p.write_bytes(program())
    return p


@pytest.fixture
def ram(run, exe, tmp_path):
    def go(game, *args):
        run(exe, game, "--frames", 5, "--dump", tmp_path / "d", *args)
        return (tmp_path / "d").read_bytes()[EWRAM:]
    return go


def make(root, game, *lines):
    root.mkdir(exist_ok=True)
    (root / "mod.txt").write_text("\n".join([f"name {root.name}", f"id {port.rom_id(game.read_bytes())}", *lines]) + "\n")
    return root


def test_poke_patch_and_condition(ram, tmp_path, game):
    m = make(tmp_path / "m", game, "# Hinweis", "poke 02000400 0102", "poke 02000410 aa wenn 02000400 0102", "poke 02000420 bb wenn 02000400 0909", "patch 02000401 02 07")
    r = ram(game, "--mod", m)
    assert r[0x400] == 1 and r[0x410] == 0xAA and r[0x420] == 0 and r[0x401] in (2, 7)
    assert ram(game)[0x410] == 0


@pytest.mark.parametrize("line, said", [("poke 08000000 01", "Arbeitsspeicher"), ("poke 02000000 1", "BYTES"), ("patch 02000000 01 0203", "gleich viele"), ("poke 0203ffff 0102", "Arbeitsspeicher")])
def test_bad_lines_are_refused(exe, run, tmp_path, game, line, said):
    m = make(tmp_path / "m", game, line)
    import subprocess
    r = subprocess.run([str(exe), str(game), "--frames", "1", "--mod", str(m)], capture_output=True, text=True)
    assert r.returncode == 1 and said in r.stderr


def test_changed_module(ram, exe, run, tmp_path, game):
    before = game.read_bytes()
    new = tmp_path / "neu.gba"
    new.write_bytes(program(0x22) + b"mehr")
    assert cli.main(["mod", str(game), str(new), "-o", str(tmp_path / "m"), "--zip"]) == 0
    assert (tmp_path / "m/modul.patch").stat().st_size == 16 + 8 + 1 + 8 + 4                # ein geaendertes Byte und der Anhang
    assert ram(game, "--mod", tmp_path / "m")[0x300] == 0x22
    assert ram(game)[0x300] == 0x11 and game.read_bytes() == before
    assert sorted(zipfile.ZipFile(tmp_path / "m.zip").namelist()) == ["m/mod.txt", "m/modul.patch"]
    other = tmp_path / "anderes.gba"
    other.write_bytes(program(0x33))
    import subprocess
    r = subprocess.run([str(exe), str(other), "--frames", "1", "--mod", str(tmp_path / "m")], capture_output=True, text=True)
    assert r.returncode == 1 and "anderen Spiel" in r.stderr
    assert "Mod eingerichtet" in run(exe, game, "--install-mod", tmp_path / "m.zip")
    assert (tmp_path / f"daten/gbadecomp/mods/{port.rom_id(before)}/aktiv.txt").read_text() == "m\n"


def test_changed_code_is_interpreted(run, tmp_path, game):
    """Uebersetzter Code gilt nicht mehr, wo ein Mod das Modul aendert"""
    from gbadecomp import rom
    exe = port.port(rom.load(game), tmp_path / "o", [], 60, False, seeds=1, log=lambda s: None)
    new = tmp_path / "neu.gba"
    new.write_bytes(program(0x22))
    cli.main(["mod", str(game), str(new), "-o", str(tmp_path / "m")])
    a, b = (run(exe, game, "--frames", 20, "--hash", 5, "--mod", tmp_path / "m", *x).splitlines() for x in ([], ["--interp"]))
    assert a[:-1] == b[:-1] and "Interpreter 0.000 %" not in a[-1]
    assert run(exe, game, "--frames", 20, "--hash", 5).splitlines()[:-1] != a[:-1]


@pytest.mark.parametrize("name", ["../boese.txt", "/etc/x", "a/../../b"])
def test_zip_cannot_leave_the_folder(exe, run, tmp_path, game, name):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("mod.txt", f"name x\nid {port.rom_id(game.read_bytes())}\n")
        z.writestr(name, "x")
    (tmp_path / "x.zip").write_bytes(buf.getvalue())
    run(exe, game, "--install-mod", tmp_path / "x.zip")
    assert [p.name for p in (tmp_path / "daten").rglob("*") if p.is_file()] and not list(tmp_path.rglob("boese.txt")) and not list(tmp_path.rglob("b"))


def saver(value):
    a = Asm()
    a.to_thumb().const(4, 0x0E000123).t(0x2000 | value, 0x7020).mark("halt").branch("halt")
    return a.rom() + b"\0" * 8 + b"SRAM_V113\0\0\0"


def test_saves_move_between_computers(exe, run, tmp_path):
    game = tmp_path / "s.gba"
    game.write_bytes(saver(0x42))
    own = tmp_path / f"daten/gbadecomp/{port.rom_id(game.read_bytes())}.sav"
    own.parent.mkdir(parents=True)
    own.write_bytes(b"\x55" * 32768)
    run(exe, game, "--export-saves", tmp_path / "raus.zip")
    assert zipfile.ZipFile(tmp_path / "raus.zip").testzip() is None
    own.write_bytes(b"\0" * 32768)
    run(exe, game, "--import-saves", tmp_path / "raus.zip")
    assert own.read_bytes() == b"\x55" * 32768
    (tmp_path / "fremd.sav").write_bytes(b"\x66" * 32768)
    run(exe, game, "--import-saves", tmp_path / "fremd.sav")
    assert own.read_bytes() == b"\x66" * 32768


def test_profile_presses_a_key(exe, run, tmp_path):
    a = Asm()
    a.to_thumb().const(6, 0x02000000).const(5, 0x04000130).t(0x2000)
    a.mark("loop").t(0x8829, 0x8071, 0x7031, 0x2107, 0x7031).branch("loop")        # Tasten nach +2, Kennbyte 7 nach +0
    p = tmp_path / "p.gba"
    p.write_bytes(a.rom())
    (tmp_path / "profil.txt").write_text("name Probe\npress 02000000 07 start 3\n")
    seen = set()
    for n in range(4, 14):
        run(exe, p, "--frames", n, "--profile", tmp_path / "profil.txt", "--dump", tmp_path / "d")
        seen.add((tmp_path / "d").read_bytes()[EWRAM + 2] ^ 0xFF)
    assert 8 in seen


def picture():
    """Bild aus Kacheln: Hintergrund 0 mit einer Kachel in vier Farben"""
    a = Asm()
    a.to_thumb().const(0, 0x05000000).const(1, 0x7FFF001F).const(2, 0x03E07C00)
    a.t(0x6001, 0x6042).const(0, 0x06004000).const(1, 0x32103210)
    a.t(*(0x6001 | i << 6 for i in range(8)))                       # Kachel 0 ab 06004000
    a.const(0, 0x04000008).const(1, 0x0004).t(0x8001).const(0, 0x04000000).const(1, 0x0100).t(0x8001)
    a.mark("halt").branch("halt")
    return a.rom()


def test_graphics_pack(exe, run, tmp_path):
    p = tmp_path / "b.gba"
    p.write_bytes(picture())
    run(exe, p, "--frames", 5, "--dump-gfx", tmp_path / "m.bin")
    got = pack.read_dump((tmp_path / "m.bin").read_bytes())
    assert len(got) == 1 and next(iter(got.values())).size == (8, 8)
    assert cli.main(["pack", str(tmp_path / "m.bin"), "-o", str(tmp_path / "g")]) == 0
    hd = next((tmp_path / "g/hd").glob("*.png"))
    im = Image.open(hd).convert("RGBA")
    assert im.size == (32, 32)
    im.paste((10, 200, 30, 255), (0, 0, 32, 32))
    im.save(hd)
    assert cli.main(["pack", "--hd", str(tmp_path / "g/hd"), "-o", str(tmp_path / "p.bin")]) == 0
    (tmp_path / "s").mkdir()
    run(exe, p, "--frames", 5, "--every", 5, "--shots", tmp_path / "s", "--hd", 4, "--pack", tmp_path / "p.bin")
    shot = Image.open(tmp_path / "s/000005.ppm")                 # 15 Bit Farbe wie im GBA
    assert shot.size == (960, 640) and (8, 206, 24) in {c for _, c in shot.getcolors(1 << 20)}
    assert cli.main(["pack", str(tmp_path / "m.bin"), "--auto", "-o", str(tmp_path / "q.bin")]) == 0
    assert (tmp_path / "q.bin").read_bytes()[:12] == b"GBPK" + struct.pack("<II", 4, 1)


@pytest.mark.parametrize("data", [b"", b"GBPK", b"GBPK" + struct.pack("<II", 4, 1 << 30), b"GBPK" + struct.pack("<IIQII", 4, 1, 1, 1 << 31, 2)])
def test_broken_pack_is_refused(exe, tmp_path, game, data):
    import subprocess
    (tmp_path / "x.bin").write_bytes(data)
    assert subprocess.run([str(exe), str(game), "--frames", "1", "--pack", str(tmp_path / "x.bin")], capture_output=True).returncode == 1


def test_viewer(tmp_path, game):
    assert cli.main(["view", str(game), "-o", str(tmp_path / "v.html"), "--at", "080000c0"]) == 0
    text = (tmp_path / "v.html").read_text()
    assert "let off=192" in text and "__" not in text.split("atob(")[0]
    assert "&lt;b&gt;" in viewer.build(b"", "<b>")


def test_profiles_are_complete():
    ids = [z for p in port.PROFILES.glob("*.txt") for z in p.read_text(encoding="utf-8").splitlines() if z.startswith("id ")]
    assert len(ids) == len(set(ids)) >= 11


def test_built_in_3d_mode(exe, tmp_path, game):
    """Steckt im Programm, ist von sich aus an nichts beteiligt und laesst sich im Startmenue schalten; ohne Grafikchip bleibt das gewohnte Bild"""
    import os
    import subprocess
    active = tmp_path / "daten/gbadecomp/mods" / port.rom_id(game.read_bytes()) / "aktiv.txt"

    def play(keys, *args):
        (tmp_path / "tasten.txt").write_text(keys)
        env = {**os.environ, "XDG_DATA_HOME": str(tmp_path / "daten"), "XDG_CONFIG_HOME": str(tmp_path / "c"), "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"}
        r = subprocess.run([str(exe), str(game), "--no-learn", "--keys", str(tmp_path / "tasten.txt"), *args], capture_output=True, text=True, timeout=60, env=env)
        assert r.returncode == 0, r.stderr
        return r.stderr
    def toggle(row):                            # Startmenue, Mods, umschalten; gibt es schon einen Stand, steht "Weitermachen" davor
        play("".join(f"{5 + i} key Down\n" for i in range(row)) + "10 key Return\n14 key Return\n18 quit\n")
    toggle(3)
    assert active.read_text() == "3d-modus\n"
    assert "OpenGL 3" in play("5 key Return\n40 quit\n")
    assert "3D-Modus" not in play("5 key Return\n40 quit\n", "--no-mods")
    toggle(4)
    assert active.read_text() == ""
    assert "3D-Modus" not in play("5 key Return\n40 quit\n")

"""Bewegungen aufzeichnen und abspielen: kleine Datei, bitgleiches Spiel, eigene Spielstaende bleiben unberuehrt"""
import os
import re
import shutil
import subprocess

import pytest
from test_net import game

SCRIPT = "100 a\n130\n200 left b\n260 up\n300\n700 start\n720\n1100 r\n"


def files(root):
    return sorted(root.rglob("*.aufnahme"))


def raw(exe, tmp_path, *args):
    env = {**os.environ, "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy", "XDG_DATA_HOME": str(tmp_path / "daten"), "XDG_CONFIG_HOME": str(tmp_path / "config")}
    return subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True, timeout=90, env=env)


def go(exe, tmp_path, *args, ok=True):
    r = raw(exe, tmp_path, *args)
    assert (r.returncode == 0) == ok, r.stdout + r.stderr
    return r.stdout + r.stderr


def window(exe, tmp_path, *args, keys):
    (tmp_path / "tasten.txt").write_text(keys)
    return go(exe, tmp_path, *args, "--keys", tmp_path / "tasten.txt")



def test_replay_is_exact(exe, tmp_path):
    p, rec = game(tmp_path / "p.gba"), tmp_path / "a.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", 1200, "--input", tmp_path / "s.txt", "--capture", rec, "--dump", tmp_path / "a")
    out = go(exe, tmp_path, p, "--frames", 99999, "--replay", rec, "--dump", tmp_path / "b")
    assert "Wiedergabe zu Ende: 1200 Bilder" in out
    go(exe, tmp_path, p, "--frames", 1200, "--dump", tmp_path / "c")
    assert (tmp_path / "a").read_bytes() == (tmp_path / "b").read_bytes() != (tmp_path / "c").read_bytes()
    assert rec.stat().st_size < 30000                                       # Zustand am Anfang und ein paar Aenderungen


def test_replay_starts_from_a_state(exe, tmp_path):
    """Mitten im Spiel begonnen, und das ohne den Speicherstand weiterzugeben"""
    p, rec = game(tmp_path / "p.gba"), tmp_path / "a.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", 150, "--input", tmp_path / "s.txt", "--save-state", tmp_path / "st")
    go(exe, tmp_path, p, "--frames", 300, "--load-state", tmp_path / "st", "--input", tmp_path / "s.txt", "--capture", rec, "--dump", tmp_path / "a")
    go(exe, tmp_path, p, "--frames", 9999, "--replay", rec, "--dump", tmp_path / "b")
    assert (tmp_path / "a").read_bytes() == (tmp_path / "b").read_bytes()


def test_damaged_and_foreign_files(exe, tmp_path):
    p, rec, bad = game(tmp_path / "p.gba"), tmp_path / "a.aufnahme", tmp_path / "b.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", 1200, "--input", tmp_path / "s.txt", "--capture", rec)
    d = rec.read_bytes()
    bad.write_bytes(d[:-3])                                                 # Absturz mitten im Schreiben: der Anfang geht noch
    n = int(re.search(r"(\d+) Bilder", go(exe, tmp_path, p, "--frames", 9999, "--replay", bad)).group(1))
    assert 200 < n <= 1200
    for data, said in ((b"", "Keine Aufzeichnung"), (b"x" * 99, "Keine Aufzeichnung"), (d[:16] + bytes(8) + d[24:], "anderen Spiel"), (d[:40], "leer"), (d[:32] + b"\x04\xff\xff\xff\xff\x0f" + d[40:], "leer")):
        bad.write_bytes(data)
        assert said in go(exe, tmp_path, p, "--frames", 10, "--replay", bad, ok=False)
    for at in range(33, len(d), max(1, len(d) // 40)):                      # beliebige Fehler duerfen nichts abstuerzen lassen
        bad.write_bytes(d[:at] + bytes([d[at] ^ 0x5A]) + d[at + 1:])
        r = raw(exe, tmp_path, p, "--frames", 1300, "--replay", bad)
        assert r.returncode in (0, 1, 3, 4), r.stderr


def test_window_records_and_plays_from_the_menu(exe, tmp_path):
    p, home = game(tmp_path / "p.gba"), tmp_path / "daten"
    window(exe, tmp_path, p, "--no-learn", keys="5 key Return\n60 key F12\n70 key Escape\n400 quit\n")
    assert not files(home)                                                  # nur auf Wunsch
    # aufzeichnen, dabei sichern, laden und das Menue oeffnen
    keys = f"5 key Down\n6 key Return\n40 down Left\n90 up Left\n120 key F5\n150 down Right\n190 up Right\n220 key F7\n260 down Left\n270 key F12\n280 key Escape\n300 down Right\n340 up Right\n700 quit\n"
    window(exe, tmp_path, p, "--no-learn", "--rec", "--fps", 2, keys=keys)
    rec, = files(home)
    out = go(exe, tmp_path, p, "--frames", 9999, "--replay", rec)
    assert "Wiedergabe zu Ende: " in out and 600 < int(re.search(r"(\d+) Bilder", out).group(1)) < 700
    # im Startmenue: Weitermachen, Spielen, Stand laden, Export, Aufzeichnungen
    before = {f: f.read_bytes() for f in home.rglob("*") if f.is_file()}
    play = "".join(f"{5 + i} key Down\n" for i in range(4)) + f"10 key Return\n12 shot {tmp_path}/liste.ppm\n14 key Return\n"
    window(exe, tmp_path, p, "--no-learn", "--fps", 2, keys=play + f"300 shot {tmp_path}/spiel.ppm\n302 key F5\n900 shot {tmp_path}/ende.ppm\n905 quit\n")
    assert {f: f.read_bytes() for f in home.rglob("*") if f.is_file()} == before          # nichts gesichert, nichts ueberschrieben
    assert len({(tmp_path / f"{n}.ppm").read_bytes() for n in ("liste", "spiel", "ende")}) == 3
    # loeschen: oben umschalten, zweimal Enter
    drop = "".join(f"{5 + i} key Down\n" for i in range(4)) + "10 key Return\n12 key Up\n13 key Left\n14 key Down\n15 key Return\n"
    window(exe, tmp_path, p, "--no-learn", keys=drop + "20 quit\n")
    assert files(home)
    window(exe, tmp_path, p, "--no-learn", keys=drop + "16 key Return\n20 quit\n")
    assert not files(home)


def test_window_replay_from_the_command_line_ends_by_itself(exe, tmp_path):
    p, rec = game(tmp_path / "p.gba"), tmp_path / "a.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", 400, "--input", tmp_path / "s.txt", "--capture", rec)
    assert "Wiedergabe zu Ende\n" in window(exe, tmp_path, p, "--no-learn", "--replay", rec, keys="5000 quit\n")


def recorded(exe, tmp_path, frames=400):
    p, rec = game(tmp_path / "p.gba"), tmp_path / "a-20261231-194500.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", frames, "--input", tmp_path / "s.txt", "--capture", rec)
    return p, rec


def test_import_by_drop_and_export_from_the_menu(exe, tmp_path):
    p, rec = recorded(exe, tmp_path)
    out = tmp_path / "raus"
    out.mkdir()
    (tmp_path / "config").mkdir()
    (tmp_path / "config/user-dirs.dirs").write_text(f'XDG_DOWNLOAD_DIR="{out}"\n')
    bad = tmp_path / "b.aufnahme"
    bad.write_bytes(b"x" * 99)
    window(exe, tmp_path, p, "--no-learn", keys=f"5 drop {bad}\n20 quit\n")
    assert not files(tmp_path / "daten")
    # hereinziehen oeffnet die Seite mit den Aufzeichnungen: hoch, zweimal weiter, runter, Enter
    window(exe, tmp_path, p, "--no-learn", keys=f"5 drop {rec}\n10 key Up\n11 key Right\n12 key Right\n13 key Down\n14 key Return\n20 quit\n")
    own, = files(tmp_path / "daten")
    sent, = out.iterdir()
    assert own.read_bytes() == sent.read_bytes() == rec.read_bytes()
    assert sent.name.endswith("_20261231-194500.aufnahme")


@pytest.mark.skipif(not (shutil.which("ffmpeg") and shutil.which("ffprobe")), reason="ffmpeg fehlt")
def test_film(exe, tmp_path):
    p, rec = recorded(exe, tmp_path)
    film = tmp_path / "f.mp4"
    assert "Film fertig" in go(exe, tmp_path, p, "--replay", rec, "--film", film, "--hd", 2)
    said = subprocess.run(["ffprobe", "-v", "error", "-count_frames", "-show_entries", "stream=codec_name,width,height,nb_read_frames,duration", "-of", "default=nw=1", str(film)],
                          capture_output=True, text=True).stdout
    assert "codec_name=h264" in said and "codec_name=aac" in said and "width=480" in said and "height=320" in said and "nb_read_frames=400" in said
    assert all(6.5 < float(d) < 6.9 for d in re.findall(r"duration=([\d.]+)", said))         # Bild und Ton gleich lang
    assert sorted(f.name for f in tmp_path.glob("f.mp4*")) == ["f.mp4"]


@pytest.mark.skipif(not shutil.which("ffmpeg"), reason="ffmpeg fehlt")
def test_film_from_the_menu(exe, tmp_path):
    p, rec = recorded(exe, tmp_path)
    out = tmp_path / "raus"
    out.mkdir()
    (tmp_path / "config").mkdir()
    (tmp_path / "config/user-dirs.dirs").write_text(f'XDG_DOWNLOAD_DIR="{out}"\n')
    keys = f"5 drop {rec}\n10 key Up\n11 key Right\n13 key Down\n14 key Return\n"
    window(exe, tmp_path, p, "--no-learn", keys=keys + "16 quit\n")          # vorher geschlossen: nichts bleibt liegen
    assert not list(out.iterdir())
    for f in files(tmp_path / "daten"):
        f.unlink()
    window(exe, tmp_path, p, "--no-learn", keys=keys + "1500 quit\n")
    film, = out.iterdir()
    assert film.name.endswith("_20261231-194500.mp4") and film.read_bytes()[4:8] == b"ftyp"


def test_film_without_ffmpeg_or_recording(exe, tmp_path):
    p, rec = recorded(exe, tmp_path, 200)
    r = subprocess.run([str(exe), str(p), "--replay", str(rec), "--film", str(tmp_path / "f.mp4")], capture_output=True, text=True, timeout=60,
                       env={**os.environ, "PATH": str(tmp_path), "XDG_DATA_HOME": str(tmp_path / "daten")})
    assert r.returncode == 1 and "ffmpeg fehlt" in r.stderr
    assert not list(tmp_path.glob("f.mp4*"))
    assert "--replay" in go(exe, tmp_path, p, "--film", tmp_path / "f.mp4", ok=False)

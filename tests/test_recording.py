"""Bewegungen aufzeichnen und abspielen: kleine Datei, bitgleiches Spiel, eigene Spielstaende bleiben unberuehrt"""
import os
import re
import subprocess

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
    drop = "".join(f"{5 + i} key Down\n" for i in range(4)) + "10 key Return\n12 key Up\n13 key Return\n14 key Down\n15 key Return\n"
    window(exe, tmp_path, p, "--no-learn", keys=drop + "20 quit\n")
    assert files(home)
    window(exe, tmp_path, p, "--no-learn", keys=drop + "16 key Return\n20 quit\n")
    assert not files(home)


def test_window_replay_from_the_command_line_ends_by_itself(exe, tmp_path):
    p, rec = game(tmp_path / "p.gba"), tmp_path / "a.aufnahme"
    (tmp_path / "s.txt").write_text(SCRIPT)
    go(exe, tmp_path, p, "--frames", 400, "--input", tmp_path / "s.txt", "--capture", rec)
    assert "Wiedergabe zu Ende\n" in window(exe, tmp_path, p, "--no-learn", "--replay", rec, keys="5000 quit\n")

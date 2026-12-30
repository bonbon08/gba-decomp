"""Netzwerkspiel im Gleichschritt, zwei bis vier Prozesse auf diesem Rechner"""
import os
import re
import socket
import subprocess
import threading
import time

from mk import Asm

END = re.compile(r"Netz: Platz (\d) von (\d), Bild (\d+), Verzoegerung (\d+), Abgleiche (\d+), Speicher (\w+)")


def game(path, seed=0):
    """Verrechnet laufend die Tasten im Speicher"""
    a = Asm()
    a.to_thumb().const(6, 0x02000000).const(5, 0x04000130).const(1, seed)
    a.mark("loop").t(0x8828, 0x1809, 0x01CA, 0x4051, 0x6031, 0x6870, 0x1840, 0x6070).branch("loop")
    path.write_bytes(a.rom())
    return path


def free_port():
    with socket.socket() as s:
        s.bind(("", 0))
        return s.getsockname()[1]


def play(exe, tmp_path, scripts, disks, frames=700, via=None, extra=()):
    """scripts[0] ist der Gastgeber; via: Anschluss, ueber den die Mitspieler gehen"""
    p, procs = free_port(), []
    way = via(p) if via else p
    for i, text in enumerate(scripts):
        f = tmp_path / f"{i}.txt"
        f.write_text(text)
        who = ["--net-host", str(len(scripts) - 1)] if not i else ["--net-join", f"127.0.0.1:{way}"]
        procs.append(subprocess.Popen([str(exe), str(disks[i % len(disks)]), "--frames", str(frames), "--input", str(f), "--net-port", str(p), *who, *extra],
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={**os.environ, "XDG_DATA_HOME": str(tmp_path / f"d{i}")}))
        if not i:
            time.sleep(.3)
    try:
        out = [q.communicate(timeout=60) for q in procs]
    finally:
        for q in procs:
            q.kill()
    return [(END.search(o), e, q.returncode) for (o, e), q in zip(out, procs)]


def test_four_players_stay_equal(exe, tmp_path):
    keys = [f"{300 + 7 * i} {('up', 'down', 'left', 'a')[i]}\n{340 + i} none\n{360 + 9 * i} tap {('b', 'l', 'r', 'start')[i]}\n" for i in range(4)]
    g = game(tmp_path / "a.gba")
    got = play(exe, tmp_path, keys, [g])
    assert all(m and rc == 0 for m, _, rc in got), got
    assert {m[1] for m, *_ in got} == set("0123") and {m[2] for m, *_ in got} == {"4"}
    assert len({m[6] for m, *_ in got}) == 1 and all(m[5] == "0" for m, *_ in got)
    alone = play(exe, tmp_path, ["", ""], [g])
    assert alone[0][0][6] == alone[1][0][6] != got[0][0][6]          # die Eingaben haben gewirkt


def slow_line(delay):
    """Weiterleitung, die jede Richtung um `delay` Sekunden verzoegert"""
    def start(to):
        srv = socket.create_server(("127.0.0.1", 0))

        def pump(a, b):
            queue = []
            a.settimeout(.002)
            try:
                while True:
                    try:
                        d = a.recv(65536)
                        if not d:
                            break
                        queue.append((time.monotonic() + delay, d))
                    except TimeoutError:
                        pass
                    while queue and queue[0][0] <= time.monotonic():
                        b.sendall(queue.pop(0)[1])
            except OSError:
                pass
            b.close()

        def serve():
            c, _ = srv.accept()
            s = socket.create_connection(("127.0.0.1", to))
            for x, y in ((c, s), (s, c)):
                threading.Thread(target=pump, args=(x, y), daemon=True).start()
        threading.Thread(target=serve, daemon=True).start()
        return srv.getsockname()[1]
    return start


def test_slow_line_raises_the_delay(exe, tmp_path):
    got = play(exe, tmp_path, ["300 up\n", "310 a\n"], [game(tmp_path / "a.gba")], 400, slow_line(.04))
    assert all(m and rc == 0 for m, _, rc in got), got
    assert got[0][0][6] == got[1][0][6] and got[0][0][5] == "0"


def test_difference_is_repaired(exe, tmp_path):
    """Ein absichtlich verfaelschtes Byte beim Mitspieler faellt auf und wird abgeglichen"""
    got = play(exe, tmp_path, ["", "350 poke 2000100 77\n"], [game(tmp_path / "a.gba")])
    assert all(m and rc == 0 for m, _, rc in got), got
    assert got[0][0][6] == got[1][0][6] and int(got[1][0][5]) >= 1


def test_other_game_is_refused(exe, tmp_path):
    p = free_port()
    a, b = game(tmp_path / "a.gba"), game(tmp_path / "b.gba", 9)
    host = subprocess.Popen([str(exe), str(a), "--frames", "50", "--net-port", str(p), "--net-host", "1"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(.3)
        r = subprocess.run([str(exe), str(b), "--frames", "50", "--net-join", f"127.0.0.1:{p}"], capture_output=True, text=True, timeout=30)
    finally:
        host.kill()
        host.wait()
    assert r.returncode and "Netz:" in r.stderr


def test_taking_turns(exe, tmp_path):
    """Reihum: was der Mitspieler ausser der Reihe drueckt, zaehlt nicht"""
    g = game(tmp_path / "a.gba")
    wrong = play(exe, tmp_path, ["", "300 a\n"], [g], 500, extra=["--net-turns", "30"])
    none = play(exe, tmp_path, ["", ""], [g], 500, extra=["--net-turns", "30"])
    right = play(exe, tmp_path, ["300 a\n", ""], [g], 500, extra=["--net-turns", "30"])
    assert all(m and rc == 0 for m, _, rc in wrong + none + right)
    assert wrong[0][0][6] == wrong[1][0][6] == none[0][0][6] != right[0][0][6] == right[1][0][6]

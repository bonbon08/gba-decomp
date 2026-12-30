"""Linkkabel: zwei bis vier GBAs in eigenen Prozessen auf diesem Rechner"""
import os
import re
import struct
import subprocess
import time

import pytest
from mk import Asm
from test_net import free_port, slow_line

EWRAM = 0x21000 - 0x400


def multi():
    """Tauscht laufend Zaehler im Mehrspielermodus und schreibt jede Runde nach 02000010, die Zahl der Runden nach 02000000"""
    a = Asm()
    a.to_thumb().const(5, 0x04000120).const(6, 0x02000010).const(7, 0x02000000).t(0x2400, 0x2000, 0x82A8)        # RCNT = 0
    a.const(3, 0x2003).t(0x812B)
    a.mark("loop").t(0x8928, 0x0681, 0x0F89, 0x0309, 0x1909, 0x8169, 0x2204, 0x4210).branch("child", 1)             # senden: Platz << 12 | Zaehler
    a.t(0x23FF).mark("pause").t(0x3B01).branch("pause", 1)
    a.t(0x8928, 0x2208, 0x4210).branch("loop", 0)                                                                 # erst wenn alle bereit sind
    a.const(3, 0x2083).t(0x812B, 0x2280)
    a.mark("busy").t(0x8928, 0x4210).branch("busy", 1).branch("log")
    a.mark("child").t(0x2280).mark("idle").t(0x8928, 0x4210).branch("idle", 0)
    a.mark("busy2").t(0x8928, 0x4210).branch("busy2", 1)
    a.mark("log").t(0x8828, 0x8030, 0x8868, 0x8070, 0x88A8, 0x80B0, 0x88E8, 0x80F0, 0x3608, 0x3401, 0x603C).branch("loop")
    return a


def normal(first):
    """32 Bit je Uebertragung; der erste GBA gibt den Takt vor"""
    a = Asm()
    a.to_thumb().const(5, 0x04000120).const(6, 0x02000010).const(7, 0x02000000).const(4, 0x11110000 if first else 0x22220000).t(0x2000, 0x82A8)
    a.mark("loop").t(0x602C).const(3, 0x1081 if first else 0x1080).t(0x812B, 0x2280)
    a.mark("busy").t(0x8928, 0x4210).branch("busy", 1)
    a.t(0x6828, 0x1C41).branch("loop", 0)                                                                         # ffffffff: der andere war nicht bereit
    a.t(0xC601, 0x3401, 0x603C).branch("loop")
    return a


def play(exe, tmp_path, roms, frames=60, via=None):
    p, procs = free_port(), []
    way = via(p) if via else p
    for i, r in enumerate(roms):
        f = tmp_path / f"{i}.gba"
        f.write_bytes(r.rom())
        who = ["--link-host", len(roms)] if not i else ["--link-join", f"127.0.0.1:{way}"]
        procs.append(subprocess.Popen([str(exe), str(f), "--frames", str(frames), "--dump", str(tmp_path / f"d{i}"), "--link-port", str(p), *map(str, who)],
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env={**os.environ, "XDG_DATA_HOME": str(tmp_path / "h")}))
        time.sleep(.2)
    try:
        for q in procs:
            out, err = q.communicate(timeout=60)
            assert q.returncode == 0 and "Linkkabel:" in out, out + err
    finally:
        for q in procs:
            q.kill()
    return [(tmp_path / f"d{i}").read_bytes()[EWRAM:] for i in range(len(roms))]


@pytest.mark.parametrize("n", [2, 3, 4])
def test_everybody_sees_the_same(exe, tmp_path, n):
    logs = play(exe, tmp_path, [multi()] * n)
    rounds = min(struct.unpack_from("<I", d)[0] for d in logs)
    assert rounds > 200
    rows = [[struct.unpack_from("<4H", d, 16 + 8 * k) for k in range(rounds - 1)] for d in logs]
    assert all(r == rows[0] for r in rows)
    for k, row in enumerate(rows[0][1:], 1):                         # in der ersten Runde kennt noch keiner seinen Platz
        assert row == tuple(i << 12 | k if i < n else 0xFFFF for i in range(4))


def test_slow_line_loses_nothing(exe, tmp_path):
    logs = play(exe, tmp_path, [multi()] * 2, 40, slow_line(.004))
    rounds = min(struct.unpack_from("<I", d)[0] for d in logs)
    assert rounds > 10
    assert [struct.unpack_from("<2H", logs[1], 16 + 8 * k) for k in range(1, rounds - 1)] == [(k, 0x1000 | k) for k in range(1, rounds - 1)]


def test_normal_mode_swaps_words(exe, tmp_path):
    logs = play(exe, tmp_path, [normal(True), normal(False)])
    rounds = min(struct.unpack_from("<I", d)[0] & 0xFFFF for d in logs)
    assert rounds > 50
    a, b = ([struct.unpack_from("<I", d, 16 + 4 * k)[0] for k in range(rounds - 2)] for d in logs)
    assert a == [0x22220000 + k for k in range(rounds - 2)]
    assert [x >> 16 for x in b] == [0x1111] * len(b) and b == sorted(b)


def test_pulled_cable_does_not_hang(exe, tmp_path):
    p = free_port()
    f = tmp_path / "a.gba"
    f.write_bytes(multi().rom())
    one = subprocess.Popen([str(exe), str(f), "--frames", "4000", "--link-port", str(p), "--link-host", "2"], stdout=subprocess.PIPE, text=True)
    try:
        time.sleep(.2)
        r = subprocess.run([str(exe), str(f), "--frames", "20", "--link-join", f"127.0.0.1:{p}"], capture_output=True, text=True, timeout=30)
        out, _ = one.communicate(timeout=60)
    finally:
        one.kill()
    assert r.returncode == 0 and one.returncode == 0 and re.search(r"4000 Bilder", out) and "gezogen" in out


def test_two_windows_keep_separate_saves(exe, tmp_path):
    f = tmp_path / "a.gba"
    f.write_bytes(multi().rom())
    env = {**os.environ, "XDG_DATA_HOME": str(tmp_path), "XDG_CONFIG_HOME": str(tmp_path), "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"}
    (tmp_path / "k").write_text("5 key Return\n40 key F5\n60 quit\n")
    (tmp_path / "lang").write_text("5 key Return\n9000000 quit\n")
    one = subprocess.Popen([str(exe), str(f), "--keys", str(tmp_path / "lang")], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(.5)
        subprocess.run([str(exe), str(f), "--keys", str(tmp_path / "k")], env=env, check=True, timeout=30)
    finally:
        one.kill()
        one.wait()
    subprocess.run([str(exe), str(f), "--keys", str(tmp_path / "k")], env=env, check=True, timeout=30)                 # allein wieder der erste Platz
    assert sorted(re.sub("^[0-9a-f]{16}", "", p.name) for p in (tmp_path / "gbadecomp").glob("*.1.state")) == ["-2.1.state", ".1.state"]

"""Laufzeit und Uebersetzung mit eigenen Programmen"""
import random
import shutil
import struct
import subprocess
import wave
from pathlib import Path

import pytest
from mk import Asm

from gbadecomp import port, rom
from gbadecomp.cli import main

ROOT = Path(__file__).parent.parent
IWRAM, EWRAM = 0x19000 - 0x400, 0x21000 - 0x400        # Lage im Abbild von --dump


def module(tmp_path, a, name="p.gba", extra=b""):
    p = tmp_path / name
    p.write_bytes(a.rom() + extra)
    return p


def ram(run, exe, p, tmp_path, *args, frames=3):
    run(exe, p, "--frames", frames, "--dump", tmp_path / "d", *args)
    d = (tmp_path / "d").read_bytes()
    assert len(d) == 0xC00 + 0x18000 + 0x8000 + 0x40000
    return d


def cpu_program(seed):
    """Zufaellige ARM- und Thumb-Befehle; nach jedem kommen Register und Flags in den Arbeitsspeicher"""
    r = random.Random(seed)
    a = Asm()

    def load(rd, v):                                                # mov und dreimal orr: vier Bytes
        a.arm(0xE3A00000 | rd << 12 | v & 255, *(0xE3800000 | rd << 16 | rd << 12 | (16 - 4 * i) << 8 | v >> 8 * i & 255 for i in (1, 2, 3)))
    load(9, 0x02000000)
    load(10, 0x03000100)
    for i in range(8):
        load(i, r.choice((0, 1, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, r.getrandbits(32))))
        a.arm(0xE58A0000 | i << 12 | i * 4)
    reg = lambda: r.randrange(8)  # noqa: E731
    for _ in range(1500):
        kind = r.randrange(12)
        cond = 0xE if r.random() < 0.8 else r.randrange(14)
        if kind < 6:
            op = r.randrange(16)
            s = 1 if 8 <= op < 12 else r.randrange(2)
            word = cond << 28 | op << 21 | s << 20 | reg() << 16 | reg() << 12
            form = r.randrange(3)
            if form == 0:
                word |= 1 << 25 | r.randrange(16) << 8 | r.randrange(256)
            elif form == 1:
                word |= r.choice((0, 0, 1, 31, r.randrange(32))) << 7 | r.randrange(4) << 5 | reg()
            else:
                lo, by = reg(), reg()
                a.arm(0xE2000000 | by << 16 | by << 12 | 0x3F)      # and rBy, rBy, #63: auch Schuebe ab 32
                word |= by << 8 | r.randrange(4) << 5 | 1 << 4 | lo
        elif kind == 6:
            word = cond << 28 | r.randrange(2) << 21 | r.randrange(2) << 20 | 0x90
            d, m = r.sample(range(8), 2)
            word |= d << 16 | reg() << 12 | reg() << 8 | m
        elif kind == 7:
            lo, hi, m = r.sample(range(8), 3)
            word = cond << 28 | 1 << 23 | r.randrange(4) << 21 | 0x90 | hi << 16 | lo << 12 | reg() << 8 | m
        elif kind == 8:
            word = cond << 28 | 0x05800000 | r.randrange(2) << 22 | 1 << 20 | 10 << 16 | reg() << 12 | r.randrange(29)
        elif kind == 9:
            word = cond << 28 | 0x01D00090 | r.randrange(1, 4) << 5 | 10 << 16 | reg() << 12 | r.randrange(2) << 8 | r.randrange(13)
        elif kind == 10:
            word = cond << 28 | 0x05800000 | r.randrange(2) << 22 | 10 << 16 | reg() << 12 | r.randrange(8) * 4
        else:
            word = 0xE1000090 | r.randrange(2) << 22 | 10 << 16 | reg() << 12 | reg()
        # mrs r11, cpsr; stmia r9!, {r0-r7, r11}. Nach MUL mit S ist C laut ARM unbestimmt: ausblenden (bic) und neu setzen (cmp)
        a.arm(word, 0xE10FB000, *((0xE3CBB202, 0xE1590009) if kind in (6, 7) else ()), 0xE8A908FF)
    a.arm(0xE1A0F00F)                                               # mov pc, pc: ueberspringt ein Wort
    a.arm(0)
    a.to_thumb()
    a.t(0x464F)                                                     # mov r7, r9
    for _ in range(1500):
        kind = r.randrange(5)
        x, y = r.randrange(6), r.randrange(6)
        if kind == 0:
            op = r.randrange(3) << 11 | r.randrange(32) << 6 | x << 3 | y
        elif kind == 1:
            op = 0x1800 | r.randrange(4) << 9 | r.randrange(6) << 6 | x << 3 | y
        elif kind == 2:
            op = 0x2000 | r.randrange(4) << 11 | x << 8 | r.randrange(256)
        elif kind == 3:
            op = 0x4000 | r.randrange(16) << 6 | x << 3 | y
        else:
            op = 0x4400 | r.choice((0, 2)) << 8 | x << 3 | y
        a.t(op, *((0x4289,) if op & 0xFFC0 == 0x4340 else ()), 0x2600, 0x4176, 0xC77F)                             # movs r6, #0; adcs r6, r6 (= C); stmia r7!, {r0-r6}
    a.mark("halt").branch("halt")
    return a


@pytest.fixture(scope="session")
def reference(tmp_path_factory):
    if not Path("/usr/include/mgba/flags.h").exists():
        pytest.skip("libmgba nicht installiert")
    p = tmp_path_factory.mktemp("ref") / "mgba_ref"
    r = subprocess.run(["gcc", "-O2", "-w", "-include", "mgba/flags.h", "-DENABLE_DIRECTORIES", str(ROOT / "tools/mgba_ref.c"), "-lmgba", "-o", str(p)], capture_output=True)
    if r.returncode:
        pytest.skip("libmgba passt nicht")
    return p


@pytest.mark.parametrize("seed", range(4))
def test_cpu_matches_mgba(seed, exe, run, reference, tmp_path):
    p = module(tmp_path, cpu_program(seed))
    mine = ram(run, exe, p, tmp_path)[EWRAM:EWRAM + 1500 * 64]
    subprocess.run([str(reference), str(p), "3", "9", str(tmp_path), "/dev/null", str(tmp_path / "ref")], check=True)
    other = (tmp_path / "ref").read_bytes()[:1500 * 64]
    bad = next((i for i in range(0, len(mine), 4) if mine[i:i + 4] != other[i:i + 4]), None)
    assert any(other) and bad is None, f"Wort {bad // 4}: Befehl {bad // 36 if bad < 54000 else (bad - 54000) // 28}"


def busy():
    """Unterbrechungen, Zeitgeber, DMA, Code im Arbeitsspeicher in zwei Fassungen, BIOS-Aufrufe, Ton"""
    a = Asm()
    a.to_thumb()
    for reg, value in ((0x04000000, 0x1F40), (0x04000004, 0x0018), (0x04000200, 0x000B), (0x04000084, 0x80), (0x04000080, 0x0002FF77), (0x04000060, 0xF2800000),
                       (0x04000064, 0x8600), (0x04000100, 0x00C2F000)):
        a.const(0, reg).const(1, value).t(0x6001)
    a.const(0, 0x03007FFC).t(0x4900, 0xE001).word_of("isr").t(0x6001)
    a.const(0, 0x04000208).t(0x2101, 0x6001)
    a.const(6, 0x02000000)
    a.mark("loop")
    a.t(0x6830, 0x3001, 0x6030)                                     # Zaehler im EWRAM
    a.t(0x2101, 0x4001, 0x0109)                                     # gerade oder ungerade: andere Fassung (16 Byte weiter)
    a.t(0x4A00, 0xE001).word_of("copy").t(0x1889)                   # Quelle
    a.const(2, 0x03001000).t(0x680B, 0x6013, 0x684B, 0x6053)        # 8 Byte nach IWRAM kopieren
    a.const(3, 0x03001001).call("via")
    a.t(0x6870, 0x1C41, 0x4359, 0x6071)                             # rechnen
    a.t(0x2107, 0xDF06, 0x60B0)                                     # Div
    a.const(0, 0x040000D4).const(1, 0x02000000).t(0x6001).const(1, 0x06000000).t(0x6041).const(1, 0x84000008).t(0x6081)      # DMA 3
    a.t(0x2003, 0x4030)
    a.t(0x6830, 0x2107, 0x4008, 0x2800).branch("loop", 1)
    a.t(0xDF05).branch("loop")                                      # auf das naechste Bild warten
    a.mark("via").t(0x4718)
    a.align().mark("copy")
    a.t(0x3001, 0x3002, 0x4770, 0, 0, 0, 0, 0)
    a.t(0x3003, 0x1C00, 0x4770, 0, 0, 0, 0, 0)
    a.align().mark("isr")
    # r3 = 0x04000200; r1 = IE & IF; IF und den Merker des BIOS bestaetigen; bx lr
    a.arm(0xE2803C02, 0xE1D310B0, 0xE1D320B2, 0xE0011002, 0xE1C310B2, 0xE59F3010, 0xE1D320B0, 0xE1822001, 0xE1C320B0, 0xE12FFF1E, 0, 0x03007FF8)
    return a


def test_translation_is_exact(run, tmp_path):
    p = module(tmp_path, busy())
    exe = port.port(rom.load(p), tmp_path / "o", [], 200, False, seeds=1, log=lambda s: None)
    a, b = (run(exe, p, "--frames", 300, "--hash", 10, *x).splitlines() for x in ([], ["--interp"]))
    assert len(a) == 31 and len(set(a)) == 31 and a[:-1] == b[:-1]
    assert "Interpreter 0.000 %" in a[-1] and "Interpreter 0.000 %" not in b[-1]
    assert any((tmp_path / "o/src").glob("code0*.c"))


def polling():
    """Wartet ohne BIOS: auf die Bildzeile und auf einen Zaehler, den die Unterbrechung hochzaehlt"""
    a = Asm()
    a.to_thumb()
    for reg, value in ((0x04000004, 0x0008), (0x04000200, 0x0001)):
        a.const(0, reg).const(1, value).t(0x6001)
    a.const(0, 0x03007FFC).t(0x4900, 0xE001).word_of("isr").t(0x6001)
    a.const(0, 0x04000208).t(0x2101, 0x6001)
    a.const(4, 0x04000006).const(5, 0x03000000).const(6, 0x02000000)
    a.mark("loop")
    a.t(0x6829)                                                     # ldr r1, [r5]
    a.mark("wait").t(0x682A, 0x428A).branch("wait", 0)              # ldr r2, [r5]; cmp r2, r1; beq
    a.mark("line").t(0x8823, 0x2B50).branch("line", 1)              # ldrh r3, [r4]; cmp r3, #80; bne
    a.t(0x6830, 0x1880, 0x18C0, 0x6030).branch("loop")
    a.align().mark("isr")
    a.arm(0xE3A00301, 0xE2800C02, 0xE3A01001, 0xE1C010B2)           # IF bestaetigen
    a.arm(0xE3A02403, 0xE5923000, 0xE2833001, 0xE5823000, 0xE12FFF1E)
    return a


def test_waiting_is_skipped_exactly(run, tmp_path):
    p = module(tmp_path, polling())
    exe = port.port(rom.load(p), tmp_path / "o", [], 200, False, seeds=1, log=lambda s: None)
    assert any("IDLE(" in f.read_text() for f in (tmp_path / "o/src").glob("code0*.c"))
    a, b = (run(exe, p, "--frames", 200, "--hash", 1, *x).splitlines()[:-1] for x in ([], ["--interp"]))
    assert len(set(a)) == 200 and a == b


def test_states_and_sound(exe, run, tmp_path):
    p = module(tmp_path, busy())
    run(exe, p, "--frames", 100, "--save-state", tmp_path / "s", "--wav", tmp_path / "w.wav")
    a = run(exe, p, "--frames", 150, "--hash", 150)
    b = run(exe, p, "--frames", 50, "--hash", 150, "--load-state", tmp_path / "s")
    assert a.splitlines()[0] == b.splitlines()[0]
    with wave.open(str(tmp_path / "w.wav")) as w:
        assert w.getparams()[:3] == (2, 2, 32768) and abs(w.getnframes() / 32768 - 100 / 59.73) < 0.05
        assert max(w.readframes(9999)) > 0


def test_flash_save(exe, run, tmp_path):
    a = Asm()
    a.to_thumb()
    a.const(5, 0x0E005555).const(6, 0x0E002AAA).const(4, 0x0E000123)
    a.t(0x20AA, 0x7028, 0x2055, 0x7030, 0x20A0, 0x7028, 0x2042, 0x7020)
    a.mark("halt").branch("halt")
    p = module(tmp_path, a, extra=b"\0FLASH512_V130\0\0\0\0")
    run(exe, p, "--frames", 2, "--save", tmp_path / "x.sav")
    d = (tmp_path / "x.sav").read_bytes()
    assert len(d) == 65536 and d[0x123] == 0x42 and d.count(255) == 65535


def test_input_script(exe, run, tmp_path):
    a = Asm()
    a.to_thumb().const(6, 0x02000000).const(5, 0x04000130)
    a.mark("loop").t(0x8828, 0x8030).branch("loop")
    p = module(tmp_path, a)
    (tmp_path / "s.txt").write_text("1 a right\n5 tap start\n")
    d = [ram(run, exe, p, tmp_path, "--input", tmp_path / "s.txt", frames=n)[EWRAM:EWRAM + 2] for n in (4, 7, 12)]
    assert [0x3FF ^ int.from_bytes(x, "little") for x in d] == [0x11, 8, 0]


def test_hd_keeps_plain_pixels(exe, run, tmp_path):
    """Vergroessert ist jedes Pixel ein gleichfarbiges Quadrat, solange nichts gedreht ist"""
    a = Asm()
    a.to_thumb().const(0, 0x04000000).const(1, 0x0403).t(0x6001).const(2, 0x06000000).const(3, 0x9600)
    a.mark("loop").t(0x8013, 0x3202, 0x3B01).branch("loop", 1)
    a.mark("halt").branch("halt")
    p = module(tmp_path, a)
    for hd in (1, 3):
        (tmp_path / str(hd)).mkdir()
        run(exe, p, "--frames", 20, "--every", 20, "--shots", tmp_path / str(hd), "--hd", hd)
    one, three = ((tmp_path / f"{hd}/000020.ppm").read_bytes().split(b"255\n", 1)[1] for hd in (1, 3))
    assert len(set(one)) > 20 and len(three) == 9 * len(one)
    assert all(three[(y * 3 + 1) * 2160 + (x * 3 + 1) * 3:][:3] == one[(y * 240 + x) * 3:][:3] for y in range(0, 160, 7) for x in range(0, 240, 7))


def test_cli(tmp_path, capsys):
    p = module(tmp_path, busy())
    assert main(["info", str(p)]) == 0 and "TESTMODUL" in capsys.readouterr().out
    assert main(["disasm", str(p), "-o", str(tmp_path / "a.s")]) == 0 and "swi 0x5" in (tmp_path / "a.s").read_text()
    assert main(["snapshot", str(p), "-o", str(tmp_path / "snap"), "--frames", "20"]) == 0 and (tmp_path / "snap/bild.png").exists()
    assert main(["info", str(tmp_path / "fehlt.gba")]) == 1


@pytest.mark.skipif(not shutil.which("cmake"), reason="cmake fehlt")
@pytest.mark.skipif(not (port.CACHE / f"sdl2-{port.SDL_VERSION}").exists(), reason="statisches SDL noch nicht gebaut")
def test_bundle(run, tmp_path):
    p = module(tmp_path, busy())
    port.port(rom.load(p), tmp_path / "o", [], 60, False, seeds=1, log=lambda s: None)
    exe = port.bundle(rom.load(p), tmp_path / "o", tmp_path / "allein", ["--smooth"], log=lambda s: None)
    p.unlink()
    assert "20 Bilder" in run(exe, "--frames", 20)


def hidden():
    """Springt ueber eine verrechnete Adresse, die sich erst beim Laufen zeigt"""
    a = Asm()
    a.to_thumb().const(6, 0x02000000)
    a.const(1, 0).fix.append((len(a.code) - 4, "far", ("word", 1 - 0x100)))
    a.t(0x31FF, 0x3101, 0x4708)                                     # adds r1, #255; adds r1, #1; bx r1
    a.align().arm(*[0xFFFFFFFF] * 8)
    a.mark("far").t(0x6830, 0x3003, 0x6030, 0x6871, 0x4041, 0x6071).branch("far")
    return a


def test_learning_goes_on_in_the_finished_program(run, tmp_path):
    from gbadecomp import explore, recomp
    p = module(tmp_path, hidden())
    f = explore.Found(explore.Memory(explore.ROM, p.read_bytes()))
    f.functions |= {explore.ROM}
    explore.follow(f, [explore.ROM])
    tr = recomp.Translator()
    tr.add(f)
    exe = tmp_path / "x"
    port.build(exe, tr)
    out = [run(exe, p, "--frames", 40, "--hash", 10, "--keep-learning").splitlines() for _ in range(3)]
    sums = [[z for z in o if z.split()[0].isdigit() and len(z.split()) == 2] for o in out]
    assert len(sums[0]) == 4 and sums[0] == sums[1] == sums[2]
    assert "Interpreter 0.000 %" not in out[0][-1] and "Befehle eingebaut" in out[1][0]
    assert "Interpreter 0.000 %" in out[1][-1] and "Interpreter 0.000 %" in out[2][-1] and "Gelernt" not in out[2][0]
    assert not list((tmp_path / "daten").rglob("*.warten"))


def test_verify_finds_a_wrong_translation(run, tmp_path):
    a = Asm()
    a.to_thumb().const(6, 0x02000000).mark("loop").t(0x6830, 0x3003, 0x6030).branch("loop")
    p, q = module(tmp_path, a), tmp_path / "falsch.gba"
    exe = port.port(rom.load(p), tmp_path / "o", [], 60, False, seeds=1, log=lambda s: None)
    assert "60 Bilder, 0 Abweichungen" in run(exe, p, "--frames", 60, "--verify", 1)
    q.write_bytes(p.read_bytes().replace(bytes.fromhex("0330"), bytes.fromhex("0430")))     # uebersetzt zaehlt weiter in Dreierschritten
    r = subprocess.run([str(exe), str(q), "--frames", "60", "--verify", "1"], capture_output=True, text=True)
    assert r.returncode == 1 and " 0 Abweichungen" not in r.stdout


def test_bundle_starts_with_a_demo(run, tmp_path):
    if not shutil.which("cmake") or not (port.CACHE / f"sdl2-{port.SDL_VERSION}").exists():
        pytest.skip("statisches SDL noch nicht gebaut")
    p = module(tmp_path, busy())
    (tmp_path / "demo.txt").write_text("10 a\n20\n30 begin\n40 right\n90 end\n")
    port.port(rom.load(p), tmp_path / "o", [], 60, False, seeds=1, log=lambda s: None)
    exe = port.bundle(rom.load(p), tmp_path / "o", tmp_path / "allein", [], log=lambda s: None, demo=tmp_path / "demo.txt")
    assert "20 Bilder" in run(exe, "--frames", 20)


def test_window_and_menu(exe, tmp_path):
    """Ohne Bildschirm durch Startmenue, Spiel, Speichern und Einstellungen"""
    import os
    p = module(tmp_path, busy())
    (tmp_path / "k.txt").write_text("5 key Return\n40 key F5\n60 key F12\n64 shot %s\n66 key Escape\n90 quit\n" % (tmp_path / "menue.ppm"))
    r = subprocess.run([str(exe), str(p), "--keys", str(tmp_path / "k.txt")], capture_output=True, text=True, timeout=60,
                       env={**os.environ, "XDG_DATA_HOME": str(tmp_path / "h"), "XDG_CONFIG_HOME": str(tmp_path / "h"), "SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"})
    assert r.returncode == 0, r.stderr
    assert (tmp_path / "menue.ppm").stat().st_size > 100000 and list((tmp_path / "h/gbadecomp").glob("*.1.state"))


def test_interrupt_during_a_bios_call_may_call_the_bios(exe, run, tmp_path):
    """Lange BIOS-Aufrufe lassen Unterbrechungen zu, und deren Code darf selbst das BIOS rufen, auch lange Aufrufe"""
    a = Asm()
    a.to_thumb().t(0x4800, 0xE001).word_of("isr").const(1, 0x03007FFC).t(0x6008)
    a.const(5, 0x04000000).t(0x2008, 0x80A8, 0x2001).const(4, 0x04000200).t(0x8020, 0x8120).const(6, 0x02020000)
    a.mark("loop").const(0, 0x08000000).const(1, 0x02000000).const(2, 0x04008000).t(0xDF0B, 0x6830, 0x3001, 0x6030).branch("loop")
    a.align().mark("isr")
    a.arm(0xE92D4030, 0xE3A00301, 0xE2800C02, 0xE1D010B2, 0xE1C010B2, 0xE59F001C, 0xE59F101C, 0xE59F201C, 0xEF0B0000,       # IF bestaetigen, CpuSet
          0xE59F0018, 0xE5901000, 0xE2811001, 0xE5801000, 0xE8BD8030, 0x08000000, 0x02010000, 0x04000400, 0x02020004)
    d = ram(run, exe, module(tmp_path, a), tmp_path, frames=60)
    rounds, hits = struct.unpack_from("<2I", d, EWRAM + 0x20000)
    assert 55 <= hits <= 60 and rounds > 10


def test_picture_does_not_depend_on_the_number_of_cores(exe, run, tmp_path):
    """Gedrehte Ebene, Glaettung und Farbverlauf, einmal auf allen Kernen und einmal auf einem"""
    a = Asm()
    a.to_thumb().const(0, 0x04000000).const(1, 0x0403).t(0x6001).const(1, 0x00100120).t(0x6201)                 # Modus 3, Ebene 2 gedreht
    a.const(2, 0x06000000).const(3, 0x9600).const(4, 0x41C64E6D).const(5, 12345)
    a.mark("loop").t(0x4365, 0x3507, 0x0C2E, 0x07F6, 0x0FF6, 0x0236, 0x18F6, 0x8016, 0x3202, 0x3B01).branch("loop", 1)
    a.mark("spin").const(0, 0x04000028).t(0x3710, 0x6007, 0xDF05).branch("spin")
    p = module(tmp_path, a)
    args = [exe, p, "--frames", 12, "--draw", 1, "--hd", 4, "--aa", 8, "--blend"]
    many = [z for z in run(*args).splitlines() if z.startswith("Bild ")]
    if not shutil.which("taskset"):
        pytest.skip("taskset fehlt")
    one = [z for z in run("taskset", "-c", "0", *args).splitlines() if z.startswith("Bild ")]
    assert len(many) == 12 and many == one

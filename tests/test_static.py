"""Teile ohne laufendes Spiel: Befehle, Entpacker, Codesuche, Grafik, Klang"""
import io
import random
import struct

import pytest
from mk import Asm

from gbadecomp import arm, disasm, explore, gfx, rom, sound, unpack


def test_text_thumb():
    for op, after, want in ((0x2005, 0, "movs r0, #0x5"), (0xB510, 0, "push {r4, lr}"), (0xBD70, 0, "pop {r4-r6, pc}"), (0x4770, 0, "bx lr"), (0x1C08, 0, "adds r0, r1, #0"),
                            (0x6048, 0, "str r0, [r1, #0x4]"), (0xF000, 0xF802, "bl 0x08000108"), (0xD0FE, 0, "beq 0x08000100"), (0xDF05, 0, "swi 0x5")):
        assert arm.text_thumb(op, after, 0x08000100) == want


def test_text_arm():
    for op, want in ((0xE3A00012, "mov r0, #0x12"), (0xE92D4010, "stmdb sp!, {r4, lr}"), (0xE12FFF1E, "bx lr"), (0x03510005, ".word"), (0xE0810182, "add r0, r1, r2, lsl #3"),
                     (0xE5D01004, "ldrb r1, [r0, #0x4]"), (0xE4901004, "ldr r1, [r0], #0x4"), (0xE1A0F00E, "mov pc, lr"), (0xEAFFFFFE, "b 0x08000100"), (0xE10F0000, "mrs r0, cpsr"),
                     (0xE0C32190, "smull r2, r3, r0, r1")):
        got = arm.text_arm(op, 0x08000100)
        assert got == want or want == ".word" and got == "cmpeq r1, #0x5"


def test_wait_loops():
    """Nur Schleifen, die in jeder Runde dasselbe tun, duerfen uebersprungen werden"""
    assert arm.waits([0x8801, 0x2900], 1)                                   # ldrh r1, [r0]; cmp r1, #0
    assert not arm.waits([0x3801, 0x2800], 1)                               # subs r0, #1: zaehlt
    assert not arm.waits([0x8001, 0x2900], 1)                               # strh: schreibt
    assert not arm.waits([0x6800, 0x2800], 1)                               # ldr r0, [r0]: laeuft eine Liste entlang
    assert arm.waits([0xE5901000, 0xE3510000], 0)
    assert not arm.waits([0xE4901004, 0xE3510000], 0)                       # ldr r1, [r0], #4: wandert


def lz(data):
    out = bytearray(b"\x10" + len(data).to_bytes(3, "little"))
    i = 0
    while i < len(data):
        flags, body = 0, bytearray()
        for bit in range(8):
            if i >= len(data):
                break
            best = (0, 0)
            for d in range(1, min(i, 200) + 1):
                n = 0
                while n < 18 and i + n < len(data) and data[i + n] == data[i + n - d]:
                    n += 1
                best = max(best, (n, d))
            if best[0] >= 3:
                flags |= 128 >> bit
                body += struct.pack(">H", best[0] - 3 << 12 | best[1] - 1)
                i += best[0]
            else:
                body.append(data[i])
                i += 1
        out.append(flags)
        out += body
    return bytes(out)


def test_unpack_and_gfx(tmp_path):
    rnd = random.Random(1)
    data = bytes(rnd.choice((0, 0, 0x11, 0x23)) for _ in range(640))
    pal = struct.pack("<16H", *(rnd.randrange(0x8000) for _ in range(16)))
    pack = lz(data)
    image = bytes(64) + pack + bytes(-len(pack) & 3) + pal + bytes(64)
    assert unpack.lz77(image, 64)[0] == data
    assert unpack.lz77(image[:90], 64) is None
    assert unpack.rle(b"\x30\x0a\0\0\x83\x07\x03abcd", 0)[0] == b"\7" * 6 + b"abcd"
    assert gfx.extract(image, tmp_path, lambda s: None) == 1
    from PIL import Image
    im = Image.open(tmp_path / "0000040_lz.png")
    assert im.size == (128, 16) and im.getpixel((1, 0)) == data[0] >> 4


def test_explore_finds_tables_and_pointers():
    a = Asm()
    a.to_thumb()
    a.t(0x2801).branch("ende", 8)                               # cmp r0, #1; bhi
    a.align()
    a.t(0x0080, 0x4902, 0x1840, 0x6800, 0x4687, 0x46C0)         # lsls; ldr r1, =tabelle; adds; ldr; mov pc, r0
    a.word_of("tabelle").mark("lit")
    a.mark("tabelle").word_of("eins").word_of("zwei")
    a.mark("eins").t(0x2001).branch("ende")
    a.mark("zwei").t(0x2002)
    a.mark("ende").t(0x4770, 0)
    a.align().mark("fern").t(0xB500, 0x2003, 0xBD00, 0)
    a.word_of("fern", 1)
    m = a.marks
    f = explore.explore_rom(a.rom(), set())
    assert m["ende"] | 1 in f.insns and m["fern"] | 1 in f.functions
    assert {m["eins"] | 1, m["zwei"] | 1} <= f.leaders
    out = io.StringIO()
    assert disasm.listing(f, out) == len(f.insns) and "push {lr}" in out.getvalue()


def test_header(tmp_path):
    p = tmp_path / "x (Europe).gba"
    p.write_bytes(Asm().arm(0xEAFFFFFE).rom() + b"FLASH1M_V103\0\0\0\0")
    r = rom.load(p)
    assert (r.name, r.title, r.code, r.save, r.header_ok) == ("x", "TESTMODUL", "TEST", "Flash 128 KB", True)
    p.write_bytes(b"nichts" * 100)
    with pytest.raises(rom.RomError):
        rom.load(p)


def test_song_to_midi():
    base = sound.ROM
    pcm = bytes(range(0, 64))
    d = bytearray(0x400)
    struct.pack_into("<HHIII", d, 0x10, 0, 0x4000, 22050 << 10, 8, 64)
    d[0x20:0x60] = pcm
    struct.pack_into("<BBBBII", d, 0x100, 0, 60, 0, 0, base + 0x10, 0xFF00FF)
    # Tempo 75*2, Instrument 0, Lautstaerke 100, C-4 24 Takte, Wiederholung mit E, Tie, Ende
    track = bytes((0xBB, 75, 0xBD, 0, 0xBE, 100, 0xE7, 60, 90, 0x98, 64, 0x98, 0xCF, 67, 0x98, 0xCE, 0xB1))
    d[0x200:0x200 + len(track)] = track
    for i in range(6):
        struct.pack_into("<BBBBII", d, 0x280 + 16 * i, 1, 0, 0, 0, base + 0x100, base + 0x200)
        struct.pack_into("<IHH", d, 0x300 + 8 * i, base + 0x280 + 16 * i, 1, 1)
    s = sound.Sappy(bytes(d))
    assert s.table == 0x300 and len(s.songs) == 6
    raw, seconds, used = s.midi(s.songs[0])
    assert raw[:4] == b"MThd" and abs(seconds - 1.2) < 1e-6 and raw.count(b"\x90") == 3
    assert s.samples(used) == {0x10} and s.sample(0x10) == (pcm, 22050, 8)


def test_no_pc_in_generated_code():
    """pc hat im erzeugten C keinen Namen: auch unsinnige Befehle (Daten, als Code gelesen) muessen kompilierbar bleiben"""
    import re
    rnd = random.Random(3)
    for i in range(200000):
        op = rnd.getrandbits(32) & (0xFFFFFFFF if i & 1 else 0xF7FFFFFF)
        if arm.flow_arm(op, 0x08000000)[0] == "I":
            continue
        code = arm.emit_arm(op, 0x08000000)
        bad = [t for t in code.forms.values() if re.search(r"\bpc\b", t)] if code else []
        assert not bad, (hex(op), arm.text_arm(op, 0x08000000), bad)

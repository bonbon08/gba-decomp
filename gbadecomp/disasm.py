"""Assembler-Listing des gefundenen Codes"""
from __future__ import annotations

from typing import TextIO

from .arm import flow_arm, flow_thumb, text_arm, text_thumb
from .explore import Found

REGS = {0x00: "DISPCNT", 0x04: "DISPSTAT", 0x06: "VCOUNT", 0x08: "BG0CNT", 0x0A: "BG1CNT", 0x0C: "BG2CNT", 0x0E: "BG3CNT", 0x10: "BG0HOFS", 0x12: "BG0VOFS",
        0x14: "BG1HOFS", 0x16: "BG1VOFS", 0x18: "BG2HOFS", 0x1A: "BG2VOFS", 0x1C: "BG3HOFS", 0x1E: "BG3VOFS", 0x20: "BG2PA", 0x28: "BG2X", 0x2C: "BG2Y",
        0x30: "BG3PA", 0x38: "BG3X", 0x3C: "BG3Y", 0x40: "WIN0H", 0x42: "WIN1H", 0x44: "WIN0V", 0x46: "WIN1V", 0x48: "WININ", 0x4A: "WINOUT", 0x4C: "MOSAIC",
        0x50: "BLDCNT", 0x52: "BLDALPHA", 0x54: "BLDY", 0x60: "SOUND1CNT_L", 0x62: "SOUND1CNT_H", 0x64: "SOUND1CNT_X", 0x68: "SOUND2CNT_L", 0x6C: "SOUND2CNT_H",
        0x70: "SOUND3CNT_L", 0x72: "SOUND3CNT_H", 0x74: "SOUND3CNT_X", 0x78: "SOUND4CNT_L", 0x7C: "SOUND4CNT_H", 0x80: "SOUNDCNT_L", 0x82: "SOUNDCNT_H",
        0x84: "SOUNDCNT_X", 0x88: "SOUNDBIAS", 0x90: "WAVE_RAM", 0xA0: "FIFO_A", 0xA4: "FIFO_B", 0xB0: "DMA0SAD", 0xB4: "DMA0DAD", 0xB8: "DMA0CNT", 0xBC: "DMA1SAD",
        0xC0: "DMA1DAD", 0xC4: "DMA1CNT", 0xC6: "DMA1CNT_H", 0xC8: "DMA2SAD", 0xCC: "DMA2DAD", 0xD0: "DMA2CNT", 0xD2: "DMA2CNT_H", 0xD4: "DMA3SAD", 0xD8: "DMA3DAD",
        0xDC: "DMA3CNT", 0x100: "TM0CNT", 0x104: "TM1CNT", 0x108: "TM2CNT", 0x10C: "TM3CNT", 0x120: "SIODATA32", 0x128: "SIOCNT", 0x12A: "SIODATA8", 0x130: "KEYINPUT",
        0x132: "KEYCNT", 0x134: "RCNT", 0x200: "IE", 0x202: "IF", 0x204: "WAITCNT", 0x208: "IME"}
BIOS = {0: "SoftReset", 1: "RegisterRamReset", 2: "Halt", 3: "Stop", 4: "IntrWait", 5: "VBlankIntrWait", 6: "Div", 7: "DivArm", 8: "Sqrt", 9: "ArcTan", 10: "ArcTan2",
        11: "CpuSet", 12: "CpuFastSet", 14: "BgAffineSet", 15: "ObjAffineSet", 16: "BitUnPack", 17: "LZ77UnCompWram", 18: "LZ77UnCompVram", 19: "HuffUnComp",
        20: "RLUnCompWram", 21: "RLUnCompVram", 25: "SoundBias", 31: "MidiKey2Freq", 37: "MultiBoot"}


def name_of(v: int) -> str | None:
    """Bedeutung einer Konstante"""
    if v >> 12 == 0x4000:
        return REGS.get(v & 0xFFF)
    return {0x03007FFC: "IRQ-Vektor", 0x03007FF8: "IRQ-Merker", 0x05000000: "Palette", 0x05000200: "Figurenpalette", 0x06000000: "Bildspeicher",
            0x06010000: "Figurenkacheln", 0x07000000: "Figurenliste"}.get(v)


def listing(f: Found, out: TextIO, low: int = 0, high: int = 1 << 32) -> int:
    """Schreibt das Listing und liefert die Zahl der Befehle"""
    mem, count, end = f.mem, 0, None
    lits = f.literals
    for key in sorted(k for k in f.insns if low <= k < high):
        t, a = key & 1, key & ~1
        if end is not None and a < end:
            continue
        if end is not None and a > end:
            at = end
            while at < a:
                if at in lits and a - at >= 4:
                    v = mem.word(at)
                    note = name_of(v) or ("Funktion" if v in f.functions else "")
                    out.write(f"  {at:08x}:            .word 0x{v:08x}{'   @ ' + note if note else ''}\n")
                    at += 4
                else:
                    nxt = min((x for x in range(at + 2, min(a, at + 64), 2) if x in lits), default=None)
                    if nxt is None and a - at <= 2:
                        out.write(f"  {at:08x}:            .hword 0x{mem.half(at):04x}\n")
                        at = a
                    elif nxt is not None:
                        out.write(f"  {at:08x}:            @ {nxt - at} Bytes Daten\n")
                        at = nxt
                    else:
                        out.write(f"  {at:08x}:            @ {a - at} Bytes Daten\n")
                        at = a
        if key in f.functions:
            out.write(f"\n{'thumb' if t else 'arm'}_func sub_{a:08x}\n")
        if key in f.leaders:
            out.write(f"loc_{a:08x}:\n")
        size = f.insns[key]
        if t:
            op, op2 = mem.half(a), mem.half(a + 2)
            raw, text, flow = f"{op:04x} {op2:04x}" if size == 4 else f"{op:04x}     ", text_thumb(op, op2, a, mem.word), flow_thumb(op, op2, a)
        else:
            op = mem.word(a)
            raw, text, flow = f"{op:08x} ", text_arm(op, a, mem.word), flow_arm(op, a)
        note = ""
        if flow[0] == "S":
            note = BIOS.get(flow[1], "")
        elif "=0x" in text:
            note = name_of(int(text.rsplit("=0x", 1)[1], 16)) or ""
        elif flow[0] in "LBC":
            text = text.replace(f"0x{flow[1]:08x}", f"{'sub' if flow[1] | t in f.functions else 'loc'}_{flow[1]:08x}")
        out.write(f"  {a:08x}: {raw}  {text}{'   @ ' + note if note else ''}\n")
        end = a + size
        count += 1
    return count

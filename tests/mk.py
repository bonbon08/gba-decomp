"""Baut kleine GBA-Module ohne Assembler: rohe Befehle, Marken und Konstanten"""
import struct

from gbadecomp.rom import LOGO

BASE = 0x08000000


class Asm:
    def __init__(self):
        self.code = bytearray()
        self.marks = {}
        self.fix = []
        # Kopf: b 0x080000c0
        self.arm(0xEA00002E)
        self.code += LOGO + bytes(0xA0 - 16)
        self.code += b"TESTMODUL\0\0\0TEST01" + bytes(0xC0 - 0xB2)
        self.code[0xB2] = 0x96
        self.code[0xBD] = -(sum(self.code[0xA0:0xBD]) + 0x19) & 255

    @property
    def pc(self):
        return BASE + len(self.code)

    def arm(self, *ops):
        for op in ops:
            self.code += struct.pack("<I", op)
        return self

    def t(self, *ops):
        for op in ops:
            self.code += struct.pack("<H", op)
        return self

    def mark(self, name):
        self.marks[name] = self.pc
        return self

    def align(self):
        while len(self.code) & 3:
            self.t(0x46C0)
        return self

    def to_thumb(self):
        """add r0, pc, #1; bx r0"""
        return self.arm(0xE28F0001, 0xE12FFF10)

    def const(self, rd, value):
        """Thumb: 32-Bit-Wert in ein Register (Wert steht gleich dahinter)"""
        if len(self.code) & 2:
            self.t(0x46C0)
        self.t(0x4800 | rd << 8 | 0, 0xE001)            # ldr rd, [pc, #0]; b darueber hinweg
        return self.arm(value & 0xFFFFFFFF)

    def branch(self, name, cond=None):
        self.fix.append((len(self.code), name, cond))
        return self.t(0)

    def call(self, name):
        self.fix.append((len(self.code), name, "bl"))
        return self.t(0, 0)

    def word_of(self, name, add=0):
        self.fix.append((len(self.code), name, ("word", add)))
        return self.arm(0)

    def rom(self):
        for at, name, kind in self.fix:
            to = self.marks[name]
            off = to - (BASE + at + 4)
            if isinstance(kind, tuple):
                struct.pack_into("<I", self.code, at, to + kind[1])
            elif kind == "bl":
                struct.pack_into("<HH", self.code, at, 0xF000 | off >> 12 & 0x7FF, 0xF800 | off >> 1 & 0x7FF)
            elif kind is None:
                struct.pack_into("<H", self.code, at, 0xE000 | off >> 1 & 0x7FF)
            else:
                struct.pack_into("<H", self.code, at, 0xD000 | kind << 8 | off >> 1 & 0xFF)
        return bytes(self.code)

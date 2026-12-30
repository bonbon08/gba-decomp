"""Module lesen: .gba oder .zip, Kopf, Speicherart"""
from __future__ import annotations

import re
import zipfile
from dataclasses import dataclass
from pathlib import Path

SAVES = {b"EEPROM_V": "EEPROM", b"SRAM_V": "SRAM 32 KB", b"SRAM_F_V": "SRAM 32 KB", b"FLASH_V": "Flash 64 KB", b"FLASH512_V": "Flash 64 KB", b"FLASH1M_V": "Flash 128 KB"}
LOGO = bytes.fromhex("24ffae51699aa2213d84820a")


class RomError(Exception):
    pass


@dataclass
class Rom:
    name: str
    data: bytes

    @property
    def title(self) -> str:
        return self.data[0xA0:0xAC].rstrip(b"\0 ").decode("ascii", "replace")

    @property
    def code(self) -> str:
        return self.data[0xAC:0xB0].decode("ascii", "replace")

    @property
    def save(self) -> str:
        return next((v for k, v in SAVES.items() if k in self.data), "keiner gefunden")

    @property
    def clock(self) -> bool:
        return b"SIIRTC_V" in self.data

    @property
    def header_ok(self) -> bool:
        return self.data[0xBD] == (-(sum(self.data[0xA0:0xBD]) + 0x19)) & 255

    @property
    def used(self) -> int:
        """Laenge ohne Fuellbytes am Ende"""
        return max(len(self.data.rstrip(b"\xff")), len(self.data.rstrip(b"\0")) if self.data[-1:] == b"\0" else 0)


def load(path: Path) -> Rom:
    data = path.read_bytes()
    name = path.stem
    if data[:2] == b"PK":
        with zipfile.ZipFile(path) as z:
            names = [n for n in z.namelist() if n.lower().endswith((".gba", ".agb", ".mb"))]
            if not names:
                raise RomError(f"{path.name}: kein GBA-Modul im Archiv" + (" (DS-Module gehen nicht)" if any(n.lower().endswith(".nds") for n in z.namelist()) else ""))
            if z.getinfo(names[0]).file_size > 32 << 20:
                raise RomError(f"{path.name}: groesser als 32 MB")
            data, name = z.read(names[0]), Path(names[0]).stem
    if len(data) > 32 << 20:
        raise RomError(f"{path.name}: groesser als 32 MB")
    if len(data) < 0xC0 or data[4:16] != LOGO and data[3] != 0xEA:
        raise RomError(f"{path.name}: kein GBA-Modul")
    return Rom(re.sub(r"\s*[(\[].*", "", name).strip() or name, data)

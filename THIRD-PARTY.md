# Third-party material

gbadecomp itself is licensed under GPL-3.0-or-later (see [LICENSE](LICENSE)).

## Included in this repository

| What | Origin | Licence |
|---|---|---|
| `gbadecomp/runtime/font.h` (menu font) | rendered from DejaVu Sans Mono by `tools/make_font.py` | Bitstream Vera / Arev, [text](LICENSES/DejaVu.txt) |

Parts come from [amiga-decomp](https://github.com/bonbon08/amiga-decomp) and [c64-decomp](https://github.com/bonbon08/c64-decomp) (same author, same licence).

## Used, but not included

| What | Purpose | Licence |
|---|---|---|
| [Pillow](https://github.com/python-pillow/Pillow) | images | MIT-CMU |
| [SDL 2](https://github.com/libsdl-org/SDL) | window, sound and input of built programs; `bundle` downloads and links it statically | Zlib |
| [Ghidra](https://github.com/NationalSecurityAgency/ghidra) | optional: pseudo-C | Apache-2.0 |
| [mGBA](https://github.com/mgba-emu/mgba) (libmgba) | optional: reference for tests (`tools/mgba_ref.c`), no code taken | MPL-2.0 |

## Not included and not covered

No games, ROMs, BIOS images or data taken from them. A program built from a cartridge contains the work of that game's authors. The licence of this
project does not give you any right to it: keep such programs to yourself. Game Boy Advance, Nintendo and the names of games belong to their owners.
This project is not affiliated with them.

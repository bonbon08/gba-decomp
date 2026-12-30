# gbadecomp

[Deutsch](README.md) | **English**

Takes Game Boy Advance cartridges apart and translates games from ARM7TDMI into native Linux programs. Sister project of
[amiga-decomp](https://github.com/bonbon08/amiga-decomp) and [c64-decomp](https://github.com/bonbon08/c64-decomp).

- **Translate:** ARM and Thumb code becomes C and runs on its own GBA runtime. Translation and interpreter count the same cycles and can be checked against each other.
- **Refresh:** rotated and scaled layers and sprites at up to eight times the resolution, edge smoothing, LCD colours, pixel grid.
- **Play:** settings menu, controllers, remappable keys, save slots, fast forward. Saves are ordinary `.sav` files.
- **Take apart:** packed graphics as PNG, layers and sprites of the running game, assembly listing, pseudo-C through Ghidra.
- **Music and sounds:** songs as MIDI and samples as WAV for Nintendo's common sound driver, otherwise a WAV recording.

No BIOS image is needed.

> This project contains **no games or ROMs**. Bring your own. It is an unofficial fan project, not affiliated with the rights holders.

## Quick start

Linux, Python 3.11 or newer, `gcc` and SDL 2. `clang` speeds up building; single-file programs also need `cmake`.

```sh
python3 -m venv .venv
.venv/bin/pip install -e .
gbadecomp port game.gba -o out/port/game --play                # play; it learns meanwhile and translates afterwards
out/port/game/game out/port/game/game.gba --hd 4 --smooth      # start the translated game, F12 = settings
gbadecomp bundle game.gba --learned out/port/game -o game      # pack everything into one file
```

Program messages, the settings menu and the detailed documentation in [docs](docs) are in German.

## Licence

Copyright © 2026 bonbon08. The code is licensed under the [GNU GPL, version 3 or later](LICENSE), **without any warranty**. Third-party parts are listed in
[THIRD-PARTY.md](THIRD-PARTY.md). The licence does not cover games: a built program contains the game's code and data. **Do not distribute** it, nor the
generated C, extracted graphics or music.

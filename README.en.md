# gbadecomp

[Deutsch](README.md) | **English**

Takes Game Boy Advance cartridges apart and translates games from ARM7TDMI into native Linux programs. Sister project of
[amiga-decomp](https://github.com/bonbon08/amiga-decomp) and [c64-decomp](https://github.com/bonbon08/c64-decomp).

- **Translate:** ARM and Thumb code becomes C and runs on its own GBA runtime. Translation and interpreter count the same cycles and can be checked against each other.
- **Refresh:** rotated and scaled layers and sprites at up to eight times the resolution, smoothed edges and gradients, your own graphics packs.
- **Play:** start menu, controllers, remappable keys, autofire, save slots, fast forward, mods, moving saves.
- **Together:** link cable for two to four GBAs, in windows on one computer or on your own network. Or everybody plays one game together over the network.
- **Other devices:** Raspberry Pi (32 bit), RG350M and Nintendo Switch (homebrew).
- **Keep learning:** code that first turns up while playing is translated by the finished program at its next start.
- **Take apart:** packed graphics as PNG, layers and sprites of the running game, assembly listing, pseudo-C through Ghidra.
- **Music and sounds:** songs as MIDI and samples as WAV for Nintendo's common sound driver, otherwise a WAV recording, also per channel.
- **Interface:** everything by mouse with `gbadecomp gui`.

No BIOS image is needed.

> This project contains **no games or ROMs**. Bring your own. It is an unofficial fan project, not affiliated with the rights holders.

## Quick start

Linux, Python 3.11 or newer, `gcc` and SDL 2. `clang` speeds up building; single-file programs also need `cmake`.

```sh
python3 -m venv .venv
.venv/bin/pip install -e .
gbadecomp port game.gba -o out/port/game --play                # play; it learns meanwhile and translates afterwards
out/port/game/game out/port/game/game.gba --hd 4 --aa 8      # start the translated game, F12 = settings
gbadecomp bundle game.gba --learned out/port/game -o game      # pack everything into one file
```

More: [refreshing the picture](docs/REMASTER.en.md), [mods and saves](docs/MODS.en.md), [graphical interface](docs/GUI.en.md),
[other devices](docs/DEVICES.en.md), [performance display and recordings](docs/RECORDING.en.md). `python examples/export.py game.gba -o export` exports graphics and music and writes a page to browse them. Program messages, the menus and the
remaining pages in [docs](docs) are in German.

## Licence

Copyright © 2026 bonbon08. The code is licensed under the [GNU GPL, version 3 or later](LICENSE), **without any warranty**. Third-party parts are listed in
[THIRD-PARTY.md](THIRD-PARTY.md). The licence does not cover games: a built program contains the game's code and data. **Do not distribute** it, nor the
generated C, extracted graphics or music.

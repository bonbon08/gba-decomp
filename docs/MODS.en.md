# Mods and moving saves

[Deutsch](MODS.md) | **English** · [Back to the README](../README.en.md)

## Exporting and importing saves

Start menu → “Export und Import”. Exporting writes a ZIP file to your downloads folder with all save slots, the “Weitermachen” (continue) state and the
cartridge save. On the other computer put the file into the downloads folder and choose “Importieren”, or drop it on the start menu. Plain `.sav` files from
other programs can be dropped as well; they replace the cartridge save.

- Existing saves are backed up first: `~/.local/share/gbadecomp/ID.sicherung-DATE.zip`, which can be imported again.
- Slots with the same number are replaced, others stay.
- Archives only fit the same cartridge and a matching program version. Slots contain the game's memory: do not publish them.
- Without a window: `game --export-saves saves.zip`, `game --import-saves saves.zip`.

## Using mods

Drop a folder or ZIP on the start menu, or run `game --install-mod my_mod.zip`. Under “Mods”, Enter switches each mod on or off; the game reloads when you
leave the page. Mods live in `~/.local/share/gbadecomp/mods/ID/`. If two mods conflict, the alphabetically last folder wins.
`--no-mods` starts without any, `--mod FOLDER` tries one out.

The cartridge itself is never changed. In network games everyone needs the same mods switched on. Mods contain no programs for your computer, only data for
the emulated game.

## Making mods

A mod is a folder with `mod.txt` (required), `*.patch` (changes to the cartridge) and `pack.bin` (graphics pack).
`gbadecomp mod Original.gba -o my_mod --name "My Mod"` creates it, `--zip` also writes the file to hand out.

**mod.txt**: one entry per line, numbers in hexadecimal, `#` starts a comment.

| Line | Effect |
|---|---|
| `name Endless lives` | name in the menu |
| `info Lives stay at 9` | shown when switched on |
| `id a4cef7b1831b991e` | cartridge ID, several lines for several versions; without it the mod applies to every game |
| `raum3d` | unlocks the [3D mode](REMASTER.en.md#3d-mode) |
| `poke 03001234 09` | writes these bytes to memory every frame |
| `poke 03001234 09 wenn 02000400 4ef9` | only while these bytes are at the second address (`wenn` = if) |
| `patch 03005a3c 0138 0138` | replaces OLD with NEW as soon as OLD is there |

At most 64 bytes per line, addresses 02000000 to 0203ffff and 03000000 to 03007fff.

**Cartridge:** change a copy with any tool, then run `gbadecomp mod Original.gba Changed.gba -o my_mod`. The file holds only the changed bytes; the new
version may be longer. Changed code runs in the interpreter, everything else stays translated.

**Graphics:** see [Refreshing the picture](REMASTER.en.md#graphics-packs); add the finished pack with `--pack pack.bin`.

**Sounds** cannot be swapped for WAV files: GBA games mix their samples themselves, so only the finished mix is visible from outside.

Only share your own content, no files from the game.

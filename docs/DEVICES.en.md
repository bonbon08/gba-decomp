# Raspberry Pi, RG350M and Nintendo Switch

[Deutsch](DEVICES.md)

`bundle` builds for another device with `--target`. Learning still happens on the PC.

```
gbadecomp bundle game.gba --learned out/port/game -o Game --target pi        →  Game_pi
gbadecomp bundle game.gba --learned out/port/game -o Game --target rg350     →  Game.opk
gbadecomp bundle game.gba --learned out/port/game -o Game --target switch    →  Game.nro
```

The first time, the program fetches the tools itself into `~/.cache/gbadecomp/geraete/`.

| Device | Needed on the PC | On the device |
|---|---|---|
| Raspberry Pi, 32 bit | `clang`, `lld` | Raspberry Pi OS Bullseye or newer, `sudo apt install libsdl2-2.0-0`. Works from the first Pi on (ARMv6). Make the file executable and run it |
| RG350M | `squashfs-tools` | OpenDingux. Copy the file to `/media/sdcard/apps` or `/media/data/apps` |
| Nintendo Switch | devkitPro with `switch-dev` and `switch-sdl2`, or Docker with `devkitpro/devkita64` | Console with homebrew. Copy the file to `/switch` on the SD card and start it from the homebrew menu; better not through the album, which leaves little memory |

## Controls

| | RG350M | Switch |
|---|---|---|
| A, B, L, R, Start, Select | as labelled | as labelled, Start is +, Select is − |
| Menu | X | X |
| Press A rapidly | Y | ZL |
| Fast forward | assign it in the menu | ZR |
| Save, load state | L2, R2 | in the menu |

Everything can be remapped.

If the device cannot draw 60 frames per second, the program drops frames instead of slowing the game down. Upscaling (HD) costs too much on the weak devices and is always off on the RG350M. Edges are smoothed there by the graphics chip at full screen resolution without dropping frames; the menu entry is “Kanten glätten”. In return the picture shown is always the previous one, a delay of one sixtieth of a second.

## Saves

Save states have the same format on all devices. "Export und Import" in the start menu (see [Mods and saves](MODS.en.md)) moves them from the PC to the device and back.
The ZIP file is in `/switch/gbadecomp/` on the Switch and on the SD card (`/media/sdcard`) on the RG350M, or in the home folder (`HOME`) without a card. Put files to import in the same place.

## Limits

- Keep learning works on the Pi if `python3` and `gcc` are installed there. The RG350M translates new code to machine code while you play, without any compiler; this lasts until you quit and is redone next time. Code learned on the PC beforehand runs faster. On the Switch the rest stays with the interpreter.
- Pi and RG350M were checked with QEMU and the libraries of the device: same pictures and same save states as on the PC. For the RG350M against the libraries of OpenDingux 2022-09-22.
- Measured on a real RG350M (Mario & Luigi, without display output): about 10 ms per frame; 60 frames per second allow 16.7 ms.
- The program starts on a real Switch, but has not been tested thoroughly there. Feedback is welcome.

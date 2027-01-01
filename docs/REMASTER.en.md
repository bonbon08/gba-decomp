# Refreshing the picture

[Deutsch](REMASTER.md) | **English** · [Back to the README](../README.en.md)

```sh
game --hd 4 --aa 8 --blend
```

`--hd` enlarges the picture and really draws rotated and scaled layers and sprites in finer detail. `--aa` rounds jagged edges, `--blend` turns colour bands
into smooth gradients, `--lcd` shows the pale colours of the device, `--raster` its pixel grid. None of this changes the game itself. Everything is in the
settings too (F12); choices made there take precedence over start options.

Up to four CPU cores share the work, and the picture is never calculated finer than the window can show. If the computer is still too slow, frames are
dropped instead of slowing the game down; a lower resolution or `--aa 4` helps then.

There is no wider picture: the games only load what is visible in 240×160 pixels.

## Graphics packs

```sh
game game.gba --dump-gfx dump.bin                       # play; tiles and sprites you see are recorded
gbadecomp pack dump.bin -o images                       # images/orig, and enlarged versions in images/hd
gbadecomp pack --hd images/hd -o pack.bin               # pack after editing
game game.gba --hd 4 --pack pack.bin
```

Edit the images in `hd` with any paint program; keep names and sizes. `pack dump.bin --auto -o pack.bin` skips the editing. **Without manual work `--aa`
usually looks better:** backgrounds are made of 8×8 tiles, and tiles enlarged one by one show faint seams. Sprites are one image each. Every colour
combination is a separate image, so fades produce many. Colours are rounded to 15 bits as on the device.

## 2.5D and light

In the menu under "Bild": "2.5D" places the layers of the game behind each other in space, with edges and shadows. The game itself runs unchanged.
Drag with the right mouse button or use the right stick to change the angle, the middle mouse button resets it.

| Licht | |
|---|---|
| Aus | depth only |
| Sonne | fixed light from the upper left |
| Tageslauf | morning to night in two minutes |
| Laterne | dark, one light follows the sprites, bright colourful sprites glow |

On the command line: `--depth 0..3 --light 0..3`. Needs OpenGL, the RG350M does not have this mode.
Edge smoothing ("Kanten glätten") works here too, all levels look the same.
Resolution, LCD colours, raster and graphics packs have no effect in 2.5D, and films show the normal picture.

## 3D mode

Built in as a mod and off by default: start menu → "Mods" → switch on "3D-Modus", go back. The settings then offer "3D-Modus" (flat, normal, deep) and
"3D-Blick" (view) under "Bild". The mod is switched per game.

Every pixel becomes a cube. Thickness follows from shape: characters are rounded, wide things become blocks, thin things stay thin, layers without holes are a wall.
This needs no preparation but does not suit every game equally well; characters have no real back, and the world ends at the edge of the screen.

Rotate: drag with the right mouse button or use the right stick. Zoom: mouse wheel. Back to the chosen view: middle mouse button or press the right stick.
"Licht" works as in 2.5D. Needs a PC with OpenGL 3; the Switch and the RG350M do not have this mode. Films show the normal picture.
Command line: `--cube 0..3`. Your own mods unlock it with the line `raum3d` in `mod.txt`.

## Profiles

A profile describes a game: its name, controls and things that should happen by themselves. `--profile FILE` loads it, `bundle --profile` packs it.
Profiles and demos for the [tested games](COMPATIBILITY.md) are included.

```
name My Game
info Start begins
id a4cef7b1831b991e
hint 02000010 55 Wait here for a moment
press 02000010 55 start 100
```

`hint` and `press` apply while the given bytes are at that address: show a hint, or press a key after waiting that many frames.

`bundle --demo input.txt` plays an input script behind the start menu. The lines `900 begin` and `3000 end` set where it starts and stops.

# Performance display and recordings

[Deutsch](RECORDING.md) · [Back to the README](../README.en.md)

Both are off by default. Turn them on in the settings (F12), in the graphical interface or with a start option. Choices made in the menu take precedence over start options.

## Performance display

"Leistungsanzeige" under "Bild", or `--fps 1` (short) and `--fps 2` (detailed). It sits in the top left corner and is updated twice a second.

| Value | Meaning |
|---|---|
| FPS | frames shown per second |
| Tempo | frames computed compared to a real GBA; 100 % is right. A lower FPS at 100 % means that frames are being skipped |
| Spiel, Bild, Ausgabe | milliseconds per frame for running the game, for upscaling and smoothing, for drawing the window |
| Last | share of the time spent computing |
| längstes | the slowest pass since the last update; shows stutter |
| Interpreter | instructions per frame that were not translated. A high number means that learning again is worth it |

## VSync

"VSync" under "Bild" is on: frames are only shown when the screen refreshes, so the picture does not tear. On a 60 Hz screen the game follows the screen exactly, every frame stays for the same time.
The sound is stretched or squeezed inaudibly so that it never runs dry. On the RG350M and the Switch VSync is always on.

## Recording movements

"Bewegungen aufzeichnen" under "Spiel", or `--rec`. While the option is on, every game gets its own file. It holds no video, only the state at the start and then the changes of keys, joystick and mouse.
A good three minutes of random input took about 4 KB with two cartridges.

To watch one, choose "Aufzeichnungen" in the start menu; the entry appears with the first recording. The runtime then computes the game again from the stored input. Meanwhile your own input, saving and loading are locked; F12 pauses, fast forward works. Your saves stay untouched. The top line sets what Enter does: play ("abspielen"), make an MP4 ("als MP4", PC only), export ("exportieren") or delete ("löschen").

```sh
game game.gba --capture run.aufnahme                       # record to this file
game game.gba --replay run.aufnahme                        # play in the window, then quit
game game.gba --replay run.aufnahme --frames 999999        # compute without a window, reports differences
```

## From the device to the PC

1. On the device open "Aufzeichnungen" in the start menu, switch the top line to "exportieren" and choose the recording.
2. On the RG350M the file is on the SD card (`/media/sdcard`, or in the home folder without a card), on the Switch in `/switch/gbadecomp/`, on the PC in Downloads.
3. On the PC drop the file onto the game window. It then shows up in the list.

## MP4 film

The PC turns any recording into a film with sound, even at a higher resolution than you played in. This needs `ffmpeg`.

- In the start menu under "Aufzeichnungen" switch the top line to "als MP4". The film is made in the background and saved to Downloads, enlarged at least four times. Closing the game before that cancels it.
- In the GUI: "Aufzeichnung als MP4 …".
- Without a window:

```sh
game game.gba --replay run.aufnahme --film run.mp4 --hd 4
```

If the program reports a difference, the film no longer shows exactly what happened from there on. It is best to build device and PC from the same version.

## Good to know

- The files are in `~/.local/share/gbadecomp/aufnahmen/` and end in `.aufnahme`. They work on PC, Pi, RG350M and Switch if the same version of the same game is there.
- Every 512 frames the file has a checksum of the memory. If playback differs, the program says from when on. This can happen with another program version, other mods or another profile.
- Recordings contain the working memory of the game and so parts of it: **do not pass them on**.
- Link cable and network games are not recorded. Runs under two seconds are dropped.
- `--record` is something else: it writes a readable input script from power-on.

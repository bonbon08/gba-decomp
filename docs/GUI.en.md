# Graphical interface

[Deutsch](GUI.md) | **English** · [Back to the README](../README.en.md)

```sh
.venv/bin/pip install -e '.[gui]'      # once, fetches PySide6
gbadecomp gui [game.gba ...]
```

![The gbadecomp window](img/gui.png)

The cartridges are listed on the left. Add new ones with “Hinzufügen …” or drop them on the window. A double click starts a translated game. The interface is in German.

| Page | Content |
|---|---|
| Spiel übersetzen | 1. learn and translate, 2. choose options and play, 3. pack everything into one file, also for [other devices](DEVICES.en.md) |
| Grafikpaket | record graphics, enlarge them, build a pack |
| Modul zerlegen | images, songs, samples, recordings, assembly and pseudo-C, with preview and playback |

- Each game gets a folder in `~/gbadecomp/`; change this on the first page, or for all with `--root`. “Entfernen” only removes the list entry.
- “Übersetzen” (translate) translates everything learned so far without a new run, for example after cancelling. After learning this happens by itself.
- The log at the bottom shows the commands. “Abbrechen” (cancel) also stops the game and the compiler.
- **While learning, close the game window instead of pressing “Abbrechen”**, otherwise the run is lost.

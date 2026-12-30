# Graphical interface

[Deutsch](GUI.md) | **English** · [Back to the README](../README.en.md)

```sh
.venv/bin/pip install -e '.[gui]'      # once, fetches PySide6
gbadecomp gui [game.gba ...]
```

The games are listed on the left. Add new ones with “Hinzufügen …” or drop them on the window. A double click starts a translated game. The interface is in German.

| Page | Content |
|---|---|
| Spielen und übersetzen | learn and translate, choose picture options, start, pack everything into one program |
| Klänge | songs as MIDI, samples and recordings as WAV, with playback |
| Grafikpaket | record graphics, enlarge them, build a pack |
| Zerlegen | packed graphics, assembly, pseudo-C and images of the running game, with preview |

- Each game gets a folder in `~/gbadecomp/`; change this at the bottom left or with `--root`. “Aus Liste nehmen” only removes the list entry.
- The log at the bottom shows the commands. “Abbrechen” (cancel) also stops the game and the compiler.
- **While learning, close the game window instead of pressing “Abbrechen”**, otherwise the run is lost.

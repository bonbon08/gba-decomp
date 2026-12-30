# gbadecomp

**Deutsch** | [English](README.en.md)

Zerlegt Module des Game Boy Advance und übersetzt Spiele vom ARM7TDMI in native Linux-Programme. Schwesterprojekt von
[amiga-decomp](https://github.com/bonbon08/amiga-decomp) und [c64-decomp](https://github.com/bonbon08/c64-decomp).

- **Übersetzen:** ARM- und Thumb-Code wird zu C und läuft mit einer eigenen GBA-Laufzeit. Übersetzung und Interpreter arbeiten taktgleich und lassen sich gegeneinander prüfen.
- **Auffrischen:** gedrehte und gezoomte Ebenen und Figuren in bis zu achtfacher Auflösung, Kantenglättung, LCD-Farben, Bildpunktraster.
- **Spielen:** Einstellungsmenü, Controller, frei belegbare Tasten, Speicherplätze, Schnelllauf. Spielstände als gewöhnliche `.sav`.
- **Zerlegen:** gepackte Grafik als PNG, Ebenen und Figuren aus dem laufenden Spiel, Assembler-Listing, Pseudo-C über Ghidra.
- **Musik und Klänge:** Lieder als MIDI und Samples als WAV beim verbreiteten Nintendo-Soundtreiber, sonst Mitschnitt als WAV.

Ein BIOS-Abbild ist **nicht** nötig.

> Dieses Projekt enthält **keine Spiele oder ROMs**. Du brauchst eigene. Es ist ein inoffizielles Fanprojekt ohne Verbindung zu den Rechteinhabern.

## Installation

Linux mit Python ab 3.11, `gcc` und SDL 2. `clang` beschleunigt das Übersetzen, für Programme aus einer einzigen Datei ist auch `cmake` nötig.

```sh
python3 -m venv .venv
.venv/bin/pip install -e .
```

## In drei Schritten zum eigenen Programm

```sh
gbadecomp port spiel.gba -o out/port/spiel --play                 # spielen; dabei wird gelernt, danach übersetzt
out/port/spiel/spiel out/port/spiel/spiel.gba --hd 4 --smooth     # übersetztes Spiel starten, F12 = Einstellungen
gbadecomp bundle spiel.gba --learned out/port/spiel -o spiel      # alles in eine Datei packen
```

Ohne `--play` spielt das Programm selbst ein paar tausend Bilder mit zufälligen Tasten. Der Code im Modul wird größtenteils auch ohne Spielen gefunden.
Was trotzdem fehlt, führt der Interpreter aus.

## Dokumentation

| Seite | Inhalt |
|---|---|
| [Spiele nach C übersetzen](docs/GAMES.md) | Übersetzer, Bedienung, Tasten, Optionen, Eingabeskripte |
| [Module zerlegen](docs/ANALYSIS.md) | Grafik, Musik, Assembler, Pseudo-C |
| [Getestet und Grenzen](docs/COMPATIBILITY.md) | was gemessen wurde, was fehlt |
| [Mitmachen](CONTRIBUTING.md) | Fehlerberichte, Tests |

Meldungen des Programms und das Einstellungsmenü sind deutsch.

## Lizenz und Rechtliches

Copyright © 2026 bonbon08. Der Programmcode steht unter der [GNU GPL, Version 3 oder neuer](LICENSE). Er wird **ohne jede Gewährleistung und Haftung**
bereitgestellt, soweit das Gesetz es zulässt. Fremde Bestandteile und ihre Lizenzen stehen in [THIRD-PARTY.md](THIRD-PARTY.md).

Die Lizenz gilt nicht für Spiele. Ein gebautes Programm enthält Code und Daten des Spiels. Es **darf nicht weitergegeben werden**; dasselbe gilt für
erzeugtes C, herausgeholte Bilder und Musik.

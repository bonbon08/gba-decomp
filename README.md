# gbadecomp

**Deutsch** | [English](README.en.md)

Zerlegt Module des Game Boy Advance und übersetzt Spiele vom ARM7TDMI in native Linux-Programme. Schwesterprojekt von
[amiga-decomp](https://github.com/bonbon08/amiga-decomp) und [c64-decomp](https://github.com/bonbon08/c64-decomp).

- **Übersetzen:** ARM- und Thumb-Code wird zu C und läuft mit einer eigenen GBA-Laufzeit. Übersetzung und Interpreter arbeiten taktgleich und lassen sich gegeneinander prüfen.
- **Auffrischen:** gedrehte und gezoomte Ebenen und Figuren in bis zu achtfacher Auflösung, geglättete Kanten und Farbverläufe, eigene Grafikpakete.
- **Spielen:** Startmenü, Controller, frei belegbare Tasten, Dauerfeuer, Speicherplätze, Schnelllauf, Mods, Umzug von Spielständen.
- **Zu mehreren:** Linkkabel für zwei bis vier GBAs, in Fenstern auf einem Rechner oder im eigenen Netz. Oder alle gemeinsam ein Spiel über das Netzwerk.
- **Andere Geräte:** Raspberry Pi (32 Bit), RG350M und Nintendo Switch (Homebrew).
- **Weiterlernen:** Was beim Spielen neu auftaucht, übersetzt das fertige Programm beim nächsten Start selbst.
- **Zerlegen:** gepackte Grafik als PNG, Ebenen und Figuren aus dem laufenden Spiel, Assembler-Listing, Pseudo-C über Ghidra.
- **Musik und Klänge:** Lieder als MIDI und Samples als WAV beim verbreiteten Nintendo-Soundtreiber, sonst Mitschnitt als WAV, auch je Kanal.
- **Oberfläche:** alles auch per Maus mit `gbadecomp gui`.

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
out/port/spiel/spiel out/port/spiel/spiel.gba --hd 4 --aa 8     # übersetztes Spiel starten, F12 = Einstellungen
gbadecomp bundle spiel.gba --learned out/port/spiel -o spiel      # alles in eine Datei packen
```

Ohne `--play` spielt das Programm selbst ein paar tausend Bilder mit zufälligen Tasten. Der Code im Modul wird größtenteils auch ohne Spielen gefunden.
Was trotzdem fehlt, führt der Interpreter aus.

## Dokumentation

| Seite | Inhalt |
|---|---|
| [Spiele nach C übersetzen](docs/GAMES.md) | Übersetzer, Bedienung, Tasten, Optionen, Eingabeskripte |
| [Pi, RG350M, Switch](docs/DEVICES.md) | Spiele für andere Geräte bauen |
| [Bild auffrischen](docs/REMASTER.md) | Auflösung, Glättung, Grafikpakete, Profile |
| [Mods und Spielstände](docs/MODS.md) | benutzen, anlegen, auf andere Rechner mitnehmen |
| [Grafische Oberfläche](docs/GUI.md) | `gbadecomp gui` |
| [Leistungsanzeige und Aufzeichnungen](docs/RECORDING.md) | Bilder je Sekunde, Spiele ohne Video aufzeichnen und abspielen |
| [Module zerlegen](docs/ANALYSIS.md) | Grafik, Musik, Assembler, Pseudo-C, [Beispiel zum Exportieren](examples/export.py) |
| [Getestet und Grenzen](docs/COMPATIBILITY.md) | was gemessen wurde, was fehlt |
| [Mitmachen](CONTRIBUTING.md) | Fehlerberichte, Tests |

Meldungen des Programms und das Einstellungsmenü sind deutsch.

## Lizenz und Rechtliches

Copyright © 2026 bonbon08. Der Programmcode steht unter der [GNU GPL, Version 3 oder neuer](LICENSE). Er wird **ohne jede Gewährleistung und Haftung**
bereitgestellt, soweit das Gesetz es zulässt. Fremde Bestandteile und ihre Lizenzen stehen in [THIRD-PARTY.md](THIRD-PARTY.md).

Die Lizenz gilt nicht für Spiele. Ein gebautes Programm enthält Code und Daten des Spiels. Es **darf nicht weitergegeben werden**; dasselbe gilt für
erzeugtes C, herausgeholte Bilder und Musik.

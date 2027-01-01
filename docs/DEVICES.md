# Raspberry Pi, RG350M und Nintendo Switch

[English](DEVICES.en.md)

`bundle` baut mit `--target` für ein anderes Gerät. Gelernt wird wie immer am PC.

```
gbadecomp bundle spiel.gba --learned out/port/spiel -o Spiel --target pi        →  Spiel_pi
gbadecomp bundle spiel.gba --learned out/port/spiel -o Spiel --target rg350     →  Spiel.opk
gbadecomp bundle spiel.gba --learned out/port/spiel -o Spiel --target switch    →  Spiel.nro
```

Die Werkzeuge holt das Programm beim ersten Mal selbst nach `~/.cache/gbadecomp/geraete/`.

| Gerät | Voraussetzung auf dem PC | Auf dem Gerät |
|---|---|---|
| Raspberry Pi, 32 Bit | `clang`, `lld` | Raspberry Pi OS ab Bullseye, `sudo apt install libsdl2-2.0-0`. Läuft vom ersten Pi an (ARMv6). Datei ausführbar machen und starten |
| RG350M | `squashfs-tools` | OpenDingux. Datei nach `/media/sdcard/apps` oder `/media/data/apps` kopieren |
| Nintendo Switch | devkitPro mit `switch-dev` und `switch-sdl2`, oder Docker mit `devkitpro/devkita64` | Konsole mit Homebrew. Datei nach `/switch` auf der Speicherkarte kopieren, im Homebrew-Menü starten; am besten nicht aus dem Album, dort ist der Speicher knapp |

## Bedienung

| | RG350M | Switch |
|---|---|---|
| A, B, L, R, Start, Select | wie beschriftet | wie beschriftet, Start ist +, Select ist − |
| Menü | X | X |
| A schnell drücken | Y | ZL |
| Vorspulen | im Menü belegen | ZR |
| Stand sichern, laden | L2, R2 | im Menü |

Alles lässt sich umbelegen.

Schafft das Gerät keine 60 Bilder je Sekunde, lässt das Programm Bilder aus, statt das Spiel zu bremsen. Vergrößerung (HD) ist für die schwachen Geräte zu teuer und auf dem RG350M fest abgeschaltet. Die Kanten glättet dort der Grafikchip in voller Bildschirmauflösung, ohne dass Bilder verloren gehen; im Menü heißt der Schalter „Kanten glätten“. Gezeigt wird dafür jeweils das vorige Bild, das kostet ein Sechzigstel Sekunde Verzögerung.

## Spielstände

Speicherstände sind auf allen Geräten gleich aufgebaut. „Export und Import“ im Startmenü (siehe [Mods und Spielstände](MODS.md)) bringt sie vom PC aufs Gerät und zurück.
Die ZIP-Datei liegt auf der Switch unter `/switch/gbadecomp/`, auf dem RG350M auf der Speicherkarte (`/media/sdcard`), ohne Karte im eigenen Ordner (`HOME`). Dort hinein kommt auch eine Datei zum Importieren.

## Grenzen

- Weiterlernen geht auf dem Pi, wenn dort `python3` und `gcc` installiert sind. Der RG350M übersetzt Neues beim Spielen sofort in Maschinencode, ganz ohne Compiler; das gilt bis zum Beenden und entsteht beim nächsten Mal wieder neu. Vorher am PC Gelerntes läuft schneller. Auf der Switch bleibt der Rest beim Interpreter.
- Geprüft sind Pi und RG350M mit QEMU und den Bibliotheken des Geräts: gleiche Bilder, gleiche Speicherstände wie am PC. Beim RG350M gegen die Bibliotheken von OpenDingux 2022-09-22.
- Auf einem echten RG350M gemessen (Mario & Luigi, ohne Bildausgabe): rund 10 ms je Bild, für 60 Bilder je Sekunde sind höchstens 16,7 ms erlaubt.
- Auf einer echten Switch startet das Programm; ausführlich ausprobiert ist es dort nicht. Rückmeldungen sind willkommen.

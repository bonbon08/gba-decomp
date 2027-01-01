# Leistungsanzeige und Aufzeichnungen

[English](RECORDING.en.md) · [Zurück zur README](../README.md)

Beides ist ab Werk aus. Eingeschaltet wird es in den Einstellungen (F12), in der Oberfläche oder mit einer Startoption. Was im Menü gewählt wurde, geht den Startoptionen vor.

## Leistungsanzeige

„Leistungsanzeige“ unter „Bild“, oder `--fps 1` (kurz) und `--fps 2` (ausführlich). Sie steht links oben und wird zweimal je Sekunde neu gerechnet.

| Angabe | Bedeutung |
|---|---|
| FPS | gezeigte Bilder je Sekunde |
| Tempo | gerechnete Bilder im Vergleich zum echten GBA; 100 % ist richtig. FPS kleiner bei 100 % Tempo heißt: es werden Bilder ausgelassen |
| Spiel, Bild, Ausgabe | Millisekunden je Bild für das Rechnen des Spiels, für Vergrößern und Glätten, für das Zeichnen im Fenster |
| Last | Anteil der Zeit, in der gerechnet wird |
| längstes | der langsamste Durchlauf seit der letzten Anzeige; verrät Ruckler |
| Interpreter | Befehle je Bild, die nicht übersetzt waren. Eine hohe Zahl heißt: noch einmal lernen lohnt sich |

## VSync

„VSync“ unter „Bild“ ist an: Gezeigt wird nur zum Bildwechsel, das Bild zerreißt nicht. Auf einem 60-Hz-Bildschirm läuft das Spiel genau im Takt des Bildschirms, jedes Bild steht gleich lang.
Der Ton wird dafür unhörbar gedehnt oder gestaucht, damit er nie leerläuft. Auf dem RG350M und der Switch ist VSync immer an.

## Bewegungen aufzeichnen

„Bewegungen aufzeichnen“ unter „Spiel“, oder `--rec`. Solange die Option an ist, bekommt jedes Spiel eine eigene Datei. Sie enthält kein Video, sondern den Zustand am Anfang und danach nur die Änderungen von Tasten, Joystick und Maus.
Zufälliges Spielen über gut drei Minuten brauchte bei zwei Modulen je rund 4 KB.

Zum Ansehen im Startmenü „Aufzeichnungen“ wählen, der Eintrag erscheint mit der ersten Aufzeichnung. Die Laufzeit rechnet das Spiel dann mit den gespeicherten Eingaben noch einmal. Währenddessen sind eigene Eingaben, Speichern und Laden gesperrt; F12 hält an, der Zeitraffer geht. Eigene Spielstände bleiben unberührt. Oben wird umgeschaltet, was Enter macht: abspielen, als MP4 (nur am PC), exportieren oder löschen.

```sh
spiel spiel.gba --capture lauf.aufnahme                       # in diese Datei aufzeichnen
spiel spiel.gba --replay lauf.aufnahme                        # im Fenster abspielen, danach Ende
spiel spiel.gba --replay lauf.aufnahme --frames 999999        # ohne Fenster nachrechnen, meldet Abweichungen
```

## Vom Gerät auf den PC

1. Auf dem Gerät im Startmenü „Aufzeichnungen“, oben „exportieren“ wählen, dann die Aufzeichnung.
2. Die Datei liegt auf dem RG350M direkt auf der Speicherkarte (`/media/sdcard`, ohne Karte im eigenen Ordner), auf der Switch unter `/switch/gbadecomp/`, am PC unter Downloads.
3. Am PC die Datei auf das Spielfenster ziehen. Sie steht dann in der Liste.

## Film als MP4

Am PC entsteht aus jeder Aufzeichnung ein Film mit Ton, auch in höherer Auflösung als beim Spielen. Nötig ist `ffmpeg`.

- Im Startmenü unter „Aufzeichnungen“ oben „als MP4“ wählen. Der Film entsteht im Hintergrund und liegt danach unter Downloads, mindestens vierfach vergrößert. Wer das Spiel vorher schließt, bricht ihn ab.
- In der Oberfläche: „Aufzeichnung als MP4 …“.
- Ohne Fenster:

```sh
spiel spiel.gba --replay lauf.aufnahme --film lauf.mp4 --hd 4
```

Meldet das Programm eine Abweichung, zeigt der Film ab dort nicht mehr genau dasselbe wie damals. Am besten Gerät und PC mit derselben Fassung bauen.

## Gut zu wissen

- Die Dateien liegen unter `~/.local/share/gbadecomp/aufnahmen/` und enden auf `.aufnahme`. Sie laufen auf PC, Pi, RG350M und Switch, wenn dort dasselbe Spiel in derselben Fassung liegt.
- Alle 512 Bilder steht eine Prüfsumme des Speichers in der Datei. Weicht die Wiedergabe ab, sagt das Programm, ab wann. Mit einer anderen Programmfassung, anderen Mods oder einem anderen Profil kann das vorkommen.
- Aufzeichnungen enthalten den Arbeitsspeicher des Spiels und damit Teile davon: **nicht weitergeben**.
- Linkkabel- und Netzwerkspiele werden nicht aufgezeichnet. Läufe unter zwei Sekunden werden verworfen.
- `--record` ist etwas anderes: es schreibt ein lesbares Eingabeskript ab dem Einschalten.

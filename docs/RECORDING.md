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

## Bewegungen aufzeichnen

„Bewegungen aufzeichnen“ unter „Spiel“, oder `--rec`. Solange die Option an ist, bekommt jedes Spiel eine eigene Datei. Sie enthält kein Video, sondern den Zustand am Anfang und danach nur die Änderungen von Tasten, Joystick und Maus.
Zufälliges Spielen über gut drei Minuten brauchte bei zwei Modulen je rund 4 KB.

Zum Ansehen im Startmenü „Aufzeichnungen“ wählen, der Eintrag erscheint mit der ersten Aufzeichnung. Die Laufzeit rechnet das Spiel dann mit den gespeicherten Eingaben noch einmal. Währenddessen sind eigene Eingaben, Speichern und Laden gesperrt; F12 hält an, der Zeitraffer geht. Eigene Spielstände bleiben unberührt. Zum Löschen oben auf „löschen“ umschalten.

```sh
spiel spiel.gba --capture lauf.aufnahme                       # in diese Datei aufzeichnen
spiel spiel.gba --replay lauf.aufnahme                        # im Fenster abspielen, danach Ende
spiel spiel.gba --replay lauf.aufnahme --frames 999999        # ohne Fenster nachrechnen, meldet Abweichungen
```

Ein Video lässt sich später daraus machen, auch in höherer Auflösung als beim Spielen:

```sh
spiel spiel.gba --replay lauf.aufnahme --hd 4 --frames 999999 --shots bilder --every 1 --wav ton.wav
ffmpeg -framerate 59.73 -pattern_type glob -i 'bilder/*.ppm' -i ton.wav -pix_fmt yuv420p film.mp4
```

Die Bilder brauchen viel Platz; für lange Läufe ist es einfacher, die Wiedergabe im Fenster mit OBS aufzunehmen.

## Gut zu wissen

- Die Dateien liegen unter `~/.local/share/gbadecomp/aufnahmen/` und enden auf `.aufnahme`. Sie laufen auf PC, Pi, RG350M und Switch, wenn dort dasselbe Spiel in derselben Fassung liegt.
- Alle 512 Bilder steht eine Prüfsumme des Speichers in der Datei. Weicht die Wiedergabe ab, sagt das Programm, ab wann. Mit einer anderen Programmfassung, anderen Mods oder einem anderen Profil kann das vorkommen.
- Aufzeichnungen enthalten den Arbeitsspeicher des Spiels und damit Teile davon: **nicht weitergeben**.
- Linkkabel- und Netzwerkspiele werden nicht aufgezeichnet. Läufe unter zwei Sekunden werden verworfen.
- `--record` ist etwas anderes: es schreibt ein lesbares Eingabeskript ab dem Einschalten.

# Bild auffrischen

**Deutsch** | [English](REMASTER.en.md) · [Zurück zur README](../README.md)

```sh
spiel --hd 4 --aa 8 --blend
```

`--hd` vergrößert und zeichnet gedrehte und gezoomte Ebenen und Figuren wirklich feiner. `--aa` rundet die Treppen an Kanten, `--blend` macht aus
Farbstreifen weiche Verläufe, `--lcd` zeigt die blassen Farben des Geräts, `--raster` das Bildpunktraster. Am Spielablauf ändert das nichts. Alles steht
auch in den Einstellungen (F12); was dort gewählt wurde, geht den Startoptionen vor.

Gerechnet wird auf bis zu vier Kernen und nie feiner, als das Fenster zeigen kann. Ist der Rechner trotzdem zu langsam, lässt das Programm Bilder aus, statt
das Spiel zu bremsen; dann helfen eine kleinere Auflösung oder `--aa 4`.

Ein breiteres Bild gibt es nicht: Die Spiele laden nur, was auf 240×160 Punkten zu sehen ist.

## Grafikpakete

```sh
spiel spiel.gba --dump-gfx mitschrift.bin               # spielen; gesehene Kacheln und Figuren werden mitgeschrieben
gbadecomp pack mitschrift.bin -o bilder                 # bilder/orig und vergrößerte Fassungen in bilder/hd
gbadecomp pack --hd bilder/hd -o paket.bin              # nach dem Bearbeiten packen
spiel spiel.gba --hd 4 --pack paket.bin
```

Die Bilder in `hd` lassen sich mit jedem Malprogramm ändern; Namen und Größe beibehalten. `pack mitschrift.bin --auto -o paket.bin` überspringt das
Bearbeiten. **Ohne Handarbeit sieht `--aa` meist besser aus:** Hintergründe bestehen aus Kacheln mit 8×8 Punkten, und einzeln vergrößerte Kacheln
zeigen an den Rändern feine Nähte. Figuren sind ein Bild am Stück. Jede Farbkombination ist ein eigenes Bild; Überblendungen ergeben deshalb viele.
Farben werden wie im Gerät auf 15 Bit gerundet.

## 2.5D und Licht

Im Menü unter „Bild“: „2.5D“ stellt die Ebenen des Spiels im Raum hintereinander, mit Kanten und Schatten. Das Spiel selbst läuft unverändert.
Den Blickwinkel ändern die rechte Maustaste (ziehen) oder der rechte Stick, die mittlere Maustaste setzt ihn zurück.

| Licht | |
|---|---|
| Aus | nur Tiefe |
| Sonne | festes Licht von links oben |
| Tageslauf | Morgen bis Nacht in zwei Minuten |
| Laterne | dunkel, ein Licht folgt den Figuren, helle bunte Figuren leuchten |

Auf der Befehlszeile: `--depth 0..3 --light 0..3`. Braucht OpenGL, auf dem RG350M gibt es den Modus nicht.
„Kanten glätten“ wirkt auch hier, gleich welche Stufe.
Auflösung, LCD-Farben, Raster und Grafikpakete wirken in 2.5D nicht, Filme zeigen das normale Bild.

## Profile

Ein Profil beschreibt ein Spiel: Name, Bedienung und Dinge, die von selbst geschehen sollen. `--profile DATEI` lädt es, `bundle --profile` packt es ein.
Mitgeliefert sind Profile und Vorführungen für die [getesteten Spiele](COMPATIBILITY.md).

```
name Mein Spiel
info Start beginnt
id a4cef7b1831b991e
hint 02000010 55 Hier kurz warten
press 02000010 55 start 100
```

`hint` und `press` gelten, solange ab der Adresse die genannten Bytes stehen: Hinweis zeigen oder Taste drücken, nach so vielen Bildern Wartezeit.

`bundle --demo eingabe.txt` spielt hinter dem Startmenü ein [Eingabeskript](GAMES.md#eingabeskripte) ab. Die Zeilen `900 begin` und `3000 end` legen fest, von wo bis wo.

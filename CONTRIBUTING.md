# Mitmachen

Fehlerberichte bitte mit Titel und Kennung aus `gbadecomp info`, der Befehlszeile und, wenn möglich, einem Eingabeskript (`--record`).
**Keine ROMs, Spielstände mit Spieldaten, erzeugtes C oder herausgeholte Grafik anhängen.**

```sh
.venv/bin/pip install -e '.[dev,gui]'
.venv/bin/pytest
```

Die Tests bauen ihre Module selbst. Ist libmgba installiert, wird die CPU mit Zufallsprogrammen gegen mGBA verglichen, sonst fällt dieser Teil weg; ebenso
die Tests der Oberfläche ohne PySide6.

Ob ein Spiel richtig übersetzt ist, zeigt der Vergleich der Prüfsummen über den gesamten Zustand:

```sh
out/port/spiel/spiel spiel.gba --frames 3000 --hash 50 --random 1 > a
out/port/spiel/spiel spiel.gba --frames 3000 --hash 50 --random 1 --interp > b
diff a b        # nur die letzte Zeile (Statistik) darf sich unterscheiden
```

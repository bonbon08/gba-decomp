# Grafische Oberfläche

**Deutsch** | [English](GUI.en.md) · [Zurück zur README](../README.md)

```sh
.venv/bin/pip install -e '.[gui]'      # einmalig, holt PySide6
gbadecomp gui [spiel.gba ...]
```

![Fenster von gbadecomp](img/gui.png)

Links stehen die Module. Neue Spiele kommen über „Hinzufügen …“ oder per Ziehen ins Fenster dazu. Ein Doppelklick startet ein übersetztes Spiel.

| Seite | Inhalt |
|---|---|
| Spiel übersetzen | 1. lernen und übersetzen, 2. einstellen und spielen, 3. alles in eine Datei packen, auch für [andere Geräte](DEVICES.md) |
| Grafikpaket | Grafik mitschneiden, vergrößern, Paket bauen |
| Modul zerlegen | Bilder, Lieder, Samples, Mitschnitt, Assembler und Pseudo-C, mit Vorschau und Abspielen |

- Jedes Spiel bekommt einen Ordner unter `~/gbadecomp/`, änderbar auf der ersten Seite oder für alle mit `--root`. „Entfernen“ löscht nur den Listeneintrag.
- „Übersetzen“ übersetzt ohne neuen Lauf alles bisher Gelernte, etwa nach einem Abbruch. Nach dem Lernen geschieht das von selbst.
- Unten steht das Protokoll mit den ausgeführten Befehlen. „Abbrechen“ beendet auch Spiel und Compiler.
- **Beim Lernen das Spielfenster schließen, nicht „Abbrechen“ drücken**, sonst geht der Lauf verloren.
- Nur auf der Kommandozeile: `mod`, Eingabeskripte und eigene Profile.

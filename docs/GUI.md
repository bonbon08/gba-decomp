# Grafische Oberfläche

**Deutsch** | [English](GUI.en.md) · [Zurück zur README](../README.md)

```sh
.venv/bin/pip install -e '.[gui]'      # einmalig, holt PySide6
gbadecomp gui [spiel.gba ...]
```

Links steht die Spieleliste. Neue Spiele kommen über „Hinzufügen …“ oder per Ziehen ins Fenster dazu. Ein Doppelklick startet ein übersetztes Spiel.

| Seite | Inhalt |
|---|---|
| Spielen und übersetzen | lernen und übersetzen, Bildoptionen wählen, starten, alles in eine Programmdatei packen |
| Klänge | Lieder als MIDI, Samples und Mitschnitte als WAV, mit Abspielen |
| Grafikpaket | Grafik mitschneiden, vergrößern, Paket bauen |
| Zerlegen | gepackte Grafik, Assembler, Pseudo-C und Bilder aus dem laufenden Spiel, mit Vorschau |

- Jedes Spiel bekommt einen Ordner unter `~/gbadecomp/`, änderbar unten links oder mit `--root`. „Aus Liste nehmen“ löscht dort nichts außer dem Listeneintrag.
- Unten steht das Protokoll mit den ausgeführten Befehlen. „Abbrechen“ beendet auch Spiel und Compiler.
- **Beim Lernen das Spielfenster schließen, nicht „Abbrechen“ drücken**, sonst geht der Lauf verloren.
- Nur auf der Kommandozeile: `view`, `mod`, Eingabeskripte und eigene Profile.

# Mods und Spielstände mitnehmen

**Deutsch** | [English](MODS.en.md) · [Zurück zur README](../README.md)

## Spielstände exportieren und importieren

Startmenü → „Export und Import“. „Exportieren“ schreibt eine ZIP-Datei in den Ordner für Downloads, mit allen Speicherplätzen, dem Stand von „Weitermachen“
und dem Spielstand des Moduls. Auf dem anderen Rechner die Datei in den Downloads-Ordner legen und „Importieren“ wählen oder sie ins Startmenü ziehen.
Einzelne `.sav`-Dateien aus anderen Programmen lassen sich genauso hineinziehen; sie ersetzen den Spielstand des Moduls.

- Vor jedem Import wird das Vorhandene gesichert: `~/.local/share/gbadecomp/KENNUNG.sicherung-DATUM.zip`. Diese Datei lässt sich wieder importieren.
- Gleich nummerierte Speicherplätze werden ersetzt, andere bleiben.
- Archive gelten nur für dasselbe Modul und eine passende Programmfassung. Speicherplätze enthalten den Arbeitsspeicher des Spiels: nicht veröffentlichen.
- Ohne Fenster: `spiel --export-saves stand.zip`, `spiel --import-saves stand.zip`.

## Mods benutzen

Ordner oder ZIP ins Startmenü ziehen, oder `spiel --install-mod mein_mod.zip`. Unter „Mods“ schaltet Enter jeden Mod an oder aus; beim Verlassen der
Seite lädt das Spiel neu. Mods liegen in `~/.local/share/gbadecomp/mods/KENNUNG/`. Bei Widersprüchen gilt der alphabetisch letzte Ordner.
`--no-mods` startet ohne, `--mod ORDNER` probiert einen Mod aus.

Das Modul selbst bleibt unverändert. Im Netzwerkspiel müssen alle dieselben Mods eingeschaltet haben. Mods enthalten keine Programme für den Rechner,
nur Daten für das nachgebildete Spiel.

## Mods machen

```
mein_mod/
  mod.txt         Pflicht
  *.patch         Änderungen am Modul
  pack.bin        Grafikpaket
```

`gbadecomp mod Original.gba -o mein_mod --name "Mein Mod"` legt den Ordner an, mit `--zip` entsteht dazu die Datei zum Weitergeben.

**mod.txt**: eine Angabe je Zeile, Zahlen hexadezimal, `#` leitet eine Bemerkung ein.

| Zeile | Wirkung |
|---|---|
| `name Unendlich Leben` | Name im Menü |
| `info Leben bleiben bei 9` | erscheint beim Einschalten |
| `id a4cef7b1831b991e` | Kennung des Moduls, mehrere Zeilen für mehrere Fassungen; ohne sie gilt der Mod überall |
| `raum3d` | schaltet den [3D-Modus](REMASTER.md#3d-modus) frei |
| `poke 03001234 09` | schreibt diese Bytes jedes Bild in den Arbeitsspeicher |
| `poke 03001234 09 wenn 02000400 4ef9` | nur solange an der zweiten Adresse diese Bytes stehen |
| `patch 03005a3c 0138 0138` | ersetzt ALT durch NEU, sobald ALT dort steht |

Höchstens 64 Bytes je Zeile, Adressen von 02000000 bis 0203ffff und 03000000 bis 03007fff.

**Modul:** Eine Kopie mit beliebigem Werkzeug ändern, dann `gbadecomp mod Original.gba Geaendert.gba -o mein_mod`. Die Datei enthält nur die geänderten
Bytes; die neue Fassung darf länger sein. Geänderter Programmcode läuft im Interpreter, der Rest bleibt übersetzt.

**Grafik:** siehe [Bild auffrischen](REMASTER.md#grafikpakete); das fertige Paket mit `--pack paket.bin` beilegen.

**Klänge** lassen sich nicht gegen WAV-Dateien tauschen: GBA-Spiele mischen ihre Samples selbst, von außen ist nur das fertige Gemisch zu sehen.

Nur eigene Inhalte weitergeben, keine Dateien aus dem Spiel.

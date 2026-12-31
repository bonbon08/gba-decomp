# Spiele nach C übersetzen

## Ablauf

1. **Messen.** Ein Interpreter führt das Spiel aus und merkt sich Einsprünge ins Modul und Code, der im Arbeitsspeicher steht.
2. **Suchen.** Von dort und vom Programmstart aus verfolgt der Übersetzer Sprünge, Sprungtabellen und Funktionszeiger durch das Modul.
3. **Übersetzen.** Jede Funktion wird zu C. Flags werden nur berechnet, wenn jemand sie liest.
4. **Bauen.** Das C wird mit der Laufzeit kompiliert. Unveränderte Teile kommen aus `~/.cache/gbadecomp`.

Code im Modul ist unveränderlich und gilt immer. Code im Arbeitsspeicher wird vor der Ausführung mit dem übersetzten Stand verglichen; passt er nicht, übernimmt der Interpreter.

```sh
gbadecomp port spiel.gba --play                       # selbst spielen
gbadecomp port spiel.gba --input demo.txt             # Eingabeskript, auch mehrfach
gbadecomp port spiel.gba --frames 20000               # Zufallsspieler, länger
gbadecomp port spiel.gba --translate                  # nicht spielen, nur Bekanntes übersetzen
```

Weitere Läufe mit demselben Ordner ergänzen das Gelernte. Große Module ergeben über eine Million Befehle; das Bauen dauert dann einige Minuten.

## Weiterlernen

Trifft das fertige Spiel auf Code, den noch niemand gesehen hat, führt der Interpreter ihn aus und merkt ihn sich. Beim nächsten Start wird er übersetzt und
dazugeladen. Dafür müssen `python3` und `gcc` oder `clang` da sein; sonst läuft alles wie bisher. Abschalten: Einstellungen → „Weiterlernen“ oder `--no-learn`.
Das Gelernte liegt in `~/.local/share/gbadecomp/gelernt`. Mit eingeschalteten Mods wird nicht gelernt.

## Startmenü

Weitermachen (letzter Stand, wird beim Beenden gesichert), Spielen, Stand laden, [Export, Import und Mods](MODS.md), Netzwerkspiel, Einstellungen. Dahinter
läuft das Spiel als Vorführung und rührt den Spielstand nicht an. `--play` überspringt das Menü.

## Netzwerkspiel

Zwei bis vier Rechner spielen **ein gemeinsames Spiel** im Gleichschritt: Alle sehen dasselbe Bild und steuern dieselbe Figur, zugleich oder reihum. Das ist
etwas anderes als das [Linkkabel](#linkkabel).

Einer wählt „Mehrspieler im Netzwerk“ → „Spiel eröffnen“, legt fest, wo es losgeht und wie gesteuert wird, und startet mit „Los geht's“. Die anderen wählen das
gefundene Spiel oder geben die Adresse ein. Alle brauchen dasselbe Modul und dieselbe Programmfassung. Gespeichert wird nur beim Gastgeber. Anschluss: TCP und
UDP 46466, die Verbindung ist nicht verschlüsselt; nur im eigenen Netz oder über ein VPN benutzen.

## Linkkabel

Zwei bis vier GBAs, jeder mit **eigenem Bild und eigenem Spielstand**, für die Mehrspielermodi der Spiele und zum Tauschen. Jeder läuft in einem eigenen Fenster,
auf demselben Rechner oder im eigenen Netz. Es müssen nicht dieselben Spiele sein, solange sie sich auch am echten Kabel verstehen.

1. In allen Spielen „Spielen“ oder „Weitermachen“ wählen.
2. In einem F12 → „Linkkabel“ → „Anbieten“; links und rechts stellen die Zahl der GBAs ein. Das ist Spieler 1.
3. In den anderen F12 → „Linkkabel“ und das gefundene Spiel wählen oder die Adresse eingeben.
4. Sobald alle da sind, erscheint „Linkkabel verbunden“. Jetzt im Spiel den Mehrspielermodus wählen.

- Laufen zwei Fenster desselben Spiels auf einem Rechner, bekommt das zweite eigene Spielstände (`KENNUNG-2.sav`). Beide Fenster hören auf dieselben Tasten,
  aber nur das aktive bekommt sie; Controller lassen sich je Fenster unter „Eingabe“ wählen.
- Speicherplätze laden und Vorspulen gehen mit eingestecktem Kabel nicht. Vor dem Tauschen im Spiel speichern.
- **Die Leitung muss schnell sein:** ein Rechner oder ein verkabeltes Netz. Über WLAN dauern Übertragungen länger; manche Spiele brechen dann mit einem Verbindungsfehler ab.
- Anschluss: TCP und UDP 46467, nicht verschlüsselt. Nur im eigenen Netz oder über ein VPN benutzen.
- Ohne Fenster: `--link-host ANZAHL`, `--link-join ADRESSE`, `--link-port`, dazu `--frames`.

Ausprobiert ist es zu zweit mit Kirby: Nightmare in Dream Land (gemeinsam im ersten Level) und Sonic Advance 2 (Wettrennen). Nicht nachgebildet sind Spielen mit nur einem Modul (Single-Pak),
der Funkadapter und Verbindungen zum GameCube.

## Tasten

Pfeiltasten, X = A, Y/Z = B, A = L, S = R, Eingabe = Start, Rücktaste = Select. Alles lässt sich im Menü neu belegen, Controller werden erkannt.

| Taste | Wirkung |
|---|---|
| F12 oder Esc | Einstellungen |
| F5 / F7 | Stand speichern / laden |
| Tab halten | Schnelllauf |
| D / C halten | A / B schnell drücken |
| F11 | Vollbild |

Spielstände liegen in `~/.local/share/gbadecomp`, wenn nicht `--save` etwas anderes sagt, Einstellungen in `~/.config/gbadecomp`.

## Startoptionen

| Option | Bedeutung |
|---|---|
| `--hd N` | Auflösung 1 bis 8-fach |
| `--aa N`, `--blend` | Kanten (2, 4, 8, 16) und Farbverläufe glätten |
| `--pack`, `--dump-gfx`, `--profile` | [Grafikpakete und Profile](REMASTER.md) |
| `--play` | ohne Startmenü |
| `--autofire N` | Dauerfeuer, N Schuss je Sekunde |
| `--lcd`, `--raster` | blasse Farben des Geräts, Bildpunktraster |
| `--save DATEI.sav` | Spielstand |
| `--mod`, `--no-mods`, `--install-mod`, `--export-saves`, `--import-saves` | [Mods und Spielstände](MODS.md) |
| `--no-learn` | nicht weiterlernen |
| `--verify N` | alle N Bilder gegen den Interpreter rechnen; Abweichungen werden gemeldet |
| `--net-host GÄSTE`, `--net-join ADRESSE`, `--net-port`, `--net-turns SEKUNDEN` | Netzwerkspiel ohne Fenster, braucht `--frames` |
| `--interp`, `--stats` | ohne Übersetzung laufen, Statistik |
| `--record DATEI`, `--input DATEI` | Eingaben aufzeichnen, abspielen |
| `--fps 1\|2`, `--rec`, `--capture DATEI`, `--replay DATEI` | [Leistungsanzeige, Bewegungen aufzeichnen und abspielen](RECORDING.md) |
| `--frames N` | ohne Fenster N Bilder rechnen |
| `--shots ORDNER --every N` | alle N Bilder ein Bildschirmfoto |
| `--hash N` | alle N Bilder eine Prüfsumme des Zustands |
| `--wav DATEI`, `--channels N` | Ton aufnehmen, Kanäle wählen (Summe aus 1, 2, 4, 8, 16, 32) |
| `--save-state`, `--load-state` | Speicherabbild am Ende schreiben, am Anfang laden |

## Eingabeskripte

Je Zeile eine Bildnummer und die ab dann gehaltenen Tasten (`a b l r start select up down left right`). `tap` drückt nur kurz, eine Zeile ohne Tasten lässt los,
`poke ADRESSE BYTES` schreibt in den Arbeitsspeicher.

```
200 tap start
300 right a
360
```

## Eine einzige Datei

`gbadecomp bundle` packt Übersetzung, Modul und SDL in ein Programm. `--pack`, `--profile` und `--demo` legen
[Grafikpaket, Profil und Vorführung](REMASTER.md) bei, `--optionen` baut Startoptionen fest ein, `--target` baut
für [Raspberry Pi, RG350M und Switch](DEVICES.md). Es enthält das Spiel: nicht weitergeben.

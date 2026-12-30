# Getestete Spiele

[Zurück zur README](../README.md)

Jedes Spiel lief 3000 Bilder (50 Sekunden) mit zufälligen Tasten, einmal übersetzt und einmal nur mit dem Interpreter. Alle 50 Bilder wurden Prüfsummen des gesamten
Zustands verglichen: **keine Abweichung**, auch nicht bei den gepackten Einzeldateien. Der Interpreter musste in diesen Läufen nichts selbst ausführen.
Durchgespielt wurde noch keines der Spiele.

| Spiel | Übersetzte Befehle im Modul | C-Funktionen |
|---|---|---|
| Donkey Kong Country | 192.808 | 2.656 |
| Kingdom Hearts: Chain of Memories | 415.080 | 5.117 |
| Kirby & the Amazing Mirror | 608.280 | 5.634 |
| Kirby: Nightmare in Dream Land | 333.172 | 5.133 |
| The Legend of Zelda: A Link to the Past | 501.191 | 7.079 |
| Pokémon Feuerrot | 561.223 | 11.544 |
| Pokémon Mystery Dungeon: Team Rot | 303.963 | 5.040 |
| Pokémon Smaragd | 1.044.180 | 15.206 |
| Sonic Advance 2 | 249.976 | 2.673 |
| Super Mario Advance 3: Yoshi's Island | 517.978 | 7.782 |
| Super Mario Advance 4: Super Mario Bros. 3 | 391.678 | 4.740 |

Zusätzlich gegen mGBA verglichen: das Rechenwerk (12 Zufallsprogramme zu je 3000 Befehlen, gleiches Ergebnis) und Bilder einfacher Testprogramme.

## Bekannte Grenzen

- **[Linkkabel](GAMES.md#linkkabel)** geht zwischen eigenen Fenstern. Zu zweit geprüft sind Kirby: Nightmare in Dream Land und Sonic Advance 2; Tauschen bei Pokémon ist nicht ausprobiert.
- **Single-Pak, Funkadapter, e-Reader** und Module mit Sensoren (Neigung, Licht) fehlen. Echtzeituhr geht.
- **[Netzwerkspiel](GAMES.md#netzwerkspiel)** ist kein Linkkabel: Alle steuern gemeinsam ein Spiel.
- **Breitbild** geht nicht, weil die Spiele nur den sichtbaren Ausschnitt laden.
- **Zeitverhalten** ist angenähert, nicht taktgenau. Unterbrechungen treten nur an Sprüngen ein.
- **BIOS-Aufrufe** sind nachgebaut, ihre Rechenzeit ist geschätzt.
- **Klang:** Donkey Kong Country ist lauter als in mGBA. Das Spiel schaltet den Ton ab und wieder an; laut GBATEK bleibt die eingestellte Lautstärke dabei erhalten, mGBA löscht sie.
- Titel ohne vollständigen Kopf und Module anderer Geräte (etwa Nintendo DS) werden nicht unterstützt.

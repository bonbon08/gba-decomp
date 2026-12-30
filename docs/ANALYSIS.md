# Module zerlegen

```sh
gbadecomp info spiel.gba                                   # Kopf, Speicherart, Klangtreiber
gbadecomp gfx spiel.gba -o grafik                          # gepackte Grafik als PNG
gbadecomp snapshot spiel.gba -o bild --frames 2000         # Ebenen, Figuren, Kacheln des laufenden Spiels
gbadecomp sound spiel.gba -o klang                         # MIDI und Samples
gbadecomp record spiel.gba -o ton.wav --frames 3600        # Ton mitschneiden, mit --stems je Kanal eine Datei
gbadecomp view spiel.gba -o grafik.html                    # ungepackte Grafik im Browser suchen
gbadecomp disasm spiel.gba -o spiel.s                      # Listing, mit --learned samt Gelerntem
gbadecomp decompile spiel.gba -o spiel.c --only 08001234   # Pseudo-C über Ghidra
```

**Alles auf einmal.** [`examples/export.py`](../examples/export.py) exportiert Grafik und Musik eines Moduls und schreibt eine Seite zum Ansehen und Anhören:

```sh
python examples/export.py spiel.gba -o export --seconds 60 --input eingabe.txt      # danach export/index.html öffnen
```

Das [Eingabeskript](GAMES.md#eingabeskripte) ist freiwillig. Damit kommt das Spiel über den Titel hinaus, und auch Figuren und Musik der Level sind dabei.

**Grafik.** `gfx` sucht Blöcke in den Formaten des BIOS (LZ77, Huffman, Lauflängen). Die Farben stammen von der nächstgelegenen Palette und sind eine Vermutung;
ohne Treffer bleibt das Bild grau. Was keine Kachelgrafik sein kann, landet als `.bin`. Ungepackte Grafik und eigene Packverfahren findet nur `snapshot`,
dort stimmen auch die Farben.

**Musik.** Viele Spiele benutzen Nintendos Treiber m4a („Sappy“). Dann entstehen je Lied eine MIDI-Datei mit Schleifenmarken und die Samples aller benutzten Instrumente.
Die Dateinamen der Samples nennen Adresse und Schleifenanfang. Die Instrumentnummern der MIDI-Datei sind die des Spiels, nicht die von General MIDI.

**Pseudo-C.** Ghidra wird über `--ghidra` oder `GHIDRA_INSTALL_DIR` gefunden. Mit `--only` dauert es Sekunden bis Minuten, das ganze Spiel lange.

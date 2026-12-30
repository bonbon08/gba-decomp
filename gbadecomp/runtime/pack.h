/* Grafikpakete: Kacheln (8 x 8) und ganze Figuren an ihrem Inhalt erkennen, mitschneiden und durch feinere Bilder ersetzen */
#ifndef PACK_H
#define PACK_H
#include "gba.h"
typedef struct { u64 key; int w, h; u16 *px; u32 *full; } Image;       /* px: Farben des Geraets, CLEAR = durchsichtig */
extern int pack_scale, pack_on;         /* Massstab des geladenen Pakets, 0: keins; pack_on: suchen oder mitschneiden */
const Image *pack_tile(u32 at, int deep, int pal);      /* at: Stelle im Bildspeicher, pal: Farbreihe bei 16 Farben */
const Image *pack_object(int n);        /* Figur nach Nummer */
int pack_load(const char *path);
int pack_dump(const char *path);
int pack_dump_save(void);
#endif

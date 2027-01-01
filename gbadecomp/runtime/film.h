/* Aufzeichnungen mitnehmen und als MP4 ausgeben. Den Film rechnet das Programm ohne Fenster, ffmpeg packt ihn */
#ifndef FILM_H
#define FILM_H
#include "gba.h"
/* der Film selbst: --replay AUFZEICHNUNG --film DATEI.mp4 */
const char *film_open(const char *path);             /* 0 oder der Grund */
int film_frame(u32 done, u32 total);                 /* das eben gerechnete Bild anhaengen; 0: ging schief */
int film_sound(const i16 *data, int n);              /* n Abtastwerte, links und rechts */
const char *film_close(int ok);                      /* Bild und Ton zusammenfuegen */
/* aus dem Menue: dasselbe Programm noch einmal im Hintergrund */
int film_start(const char *rec, char *name, int max);        /* name: Datei, die entsteht */
int film_poll(char *text, int max);                  /* 1: es gibt eine neue Meldung */
int film_busy(void);
void film_stop(void);
/* einzelne Aufzeichnung hinaus und herein */
const char *rec_export(const char *rec, char *name, int max);
const char *rec_import(const char *path);
#endif

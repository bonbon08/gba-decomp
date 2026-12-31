/* Bewegungen aufzeichnen und abspielen. Gespeichert werden nur der Zustand am Anfang und danach jede Aenderung der Eingaben;
 * die Laufzeit rechnet daraus dasselbe Spiel noch einmal. Diese Datei ist in allen drei Projekten gleich, der Teil zum Rechner steht in record_game.c */
#ifndef RECORD_H
#define RECORD_H
#include <stddef.h>
#include "cpu.h"

/* aufzeichnen */
extern int rec_auto;                         /* jedes Spiel aufzeichnen: Menue oder --rec */
const char *rec_start(const char *path);     /* 0 oder der Grund; path 0: neue Datei im Datenordner */
int rec_on(void);
void rec_mark(void);                         /* nach Neustart oder geladenem Stand: der neue Zustand kommt mit in die Datei */
int rec_frame(void);                         /* unmittelbar vor jedem gerechneten Bild. Aufzeichnung: Eingaben merken; Wiedergabe: Eingaben setzen. 0: Wiedergabe zu Ende */
int rec_stop(void);                          /* liefert die Bilder; ganz kurze Aufzeichnungen werden verworfen (0) */

/* abspielen */
const char *play_start(const char *path);    /* 0 oder der Grund */
int play_on(void);
void play_stop(void);
const char *play_result(void);               /* Meldung nach dem Ende */
int play_differs(void);                      /* Bild, ab dem der Speicher nicht mehr passt; 0: alles gleich */
u32 rec_now(void), rec_total(void);          /* Bilder */
void rec_clock(u32 frames, char *out, int max);     /* "3:07" */

typedef struct { char path[1300], when[40]; u32 frames; } RecFile;
int rec_list(RecFile *out, int max);         /* Aufzeichnungen dieses Spiels, neueste zuerst; max 0: gibt es welche? */
u64 rec_sum(const void *p, size_t n, u64 h);

/* record_game.c */
enum { REC_INPUT = 256 };
extern const double rec_rate;                /* Bilder je Sekunde */
u64 rec_game(void), rec_build(void);
int rec_folder(char *out, size_t max);       /* Datenordner und Anfang des Dateinamens, ohne Datum; 0: gibt keinen */
int rec_pack(u8 **out, size_t *n);           /* Zustand samt allem, was sonst nicht im Speicherstand steht */
int rec_unpack(const u8 *d, size_t n, int foreign);     /* foreign 1: Wiedergabe, eigene Spielstaende bleiben unberuehrt */
int rec_input_get(u8 *v);                    /* alle Eingaben dieses Bildes als Bytes, hoechstens REC_INPUT; liefert die Zahl */
void rec_input_set(const u8 *v);
u64 rec_hash(void);
#endif

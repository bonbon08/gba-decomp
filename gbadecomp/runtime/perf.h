/* Leistungsanzeige oben links im Bild; in allen drei Projekten gleich. 0: aus, 1: Bilder je Sekunde, 2: dazu, wohin die Rechenzeit geht */
#ifndef PERF_H
#define PERF_H
#include "ui.h"
enum { PERF_GAME, PERF_PICTURE, PERF_OUTPUT, PERF_SHOW, PERF_WAIT, PERF_N };
extern int perf;                             /* gueltige Stufe, --fps */
void perf_lap(int what);
u64 perf_now(void);
void perf_add(int what, u64 time);         /* anderswo gerechnet */                     /* die Zeit seit dem letzten Aufruf ging an ... */
void perf_loop(u32 frames, int drawn, u64 interpreted);     /* einmal je Schleife: Bildnummer des Spiels, gezeichnet?, Befehle des Interpreters bisher */
void perf_draw(SDL_Renderer *r, const char *more);          /* more: weitere Zeile oder 0 */
extern const char *const perf_names[3];
#endif

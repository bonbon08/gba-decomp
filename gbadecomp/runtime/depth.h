/* 2.5D: die Ebenen des Spiels stehen im Raum hintereinander, mit Kanten, Schatten und Licht. Nur die Anzeige, das Spiel merkt davon nichts */
#ifndef DEPTH_H
#define DEPTH_H
#include "gba.h"
enum { DEPTH_N = 4, LIGHT_OFF = 0, LIGHT_SUN, LIGHT_DAY, LIGHT_LAMP, LIGHT_N, TILES = 9 };       /* Ebenen 0 bis 3, Figuren nach Rang 4 bis 7, dahinter die Grundfarbe */
#ifdef HANDHELD
enum { depth = 0, light = 0, depth_ready = 0, depth_alone = 0, depth_rows = 0 };
#else
#include <SDL.h>
extern int depth_rows;                          /* so viele Bildzeilen werden gerade gerechnet */
extern int depth_alone;                         /* nur die Ebenen rechnen, nicht auch das gewohnte Bild */
extern int depth, light, depth_ready;           /* depth: 0 aus, sonst wie weit die Ebenen auseinanderstehen */
/* was ppu.c je Zeile hinterlaesst. Farben mit Rot im untersten Byte, schon mit der Deckung malgenommen */
extern u32 depth_px[TILES][SCREEN_H][SCREEN_W];
extern u8 depth_rank[4], depth_used[TILES];     /* Rang der Ebenen; was im letzten Bild vorkam */
extern u16 depth_scroll[4];
int depth_start(SDL_Renderer *r);               /* 0: geht hier nicht */
/* auch fuer den 3D-Modus */
void depth_watch(void);                         /* einmal je Bild des Spiels: wo ist die Spielfigur? */
void depth_hero(float *x, float *y);
void depth_sun(float l[8], float *dark);        /* Richtung, Sonne, Himmel */
float depth_fine(void);                         /* Anteil der Aufloesung, den der Grafikchip schafft */
void depth_picture(SDL_Renderer *r, const SDL_FRect *dst, int moved);
#endif
#endif

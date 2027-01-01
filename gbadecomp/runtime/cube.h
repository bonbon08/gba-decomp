/* 3D-Modus: jeder Bildpunkt wird ein Wuerfel, die Kamera ist frei. Nur da, wenn eine Mod mit der Zeile "raum3d" an ist */
#ifndef CUBE_H
#define CUBE_H
#include "gba.h"
enum { CUBE_N = 4, VIEW_N = 4 };
#if defined(HANDHELD) || defined(__SWITCH__)
#define NO_CUBE                                 /* zu viele Wuerfel fuer diese Grafikchips, oder nicht erprobt */
enum { cube = 0, cube_mod = 0, cube_ready = 0 };
#else
#include <SDL.h>
extern int cube, cube_mod, cube_ready;          /* cube: 0 aus, sonst wie tief der Raum ist; cube_mod: freigeschaltet */
int cube_start(SDL_Renderer *r);                /* 0: geht hier nicht */
void cube_picture(SDL_Renderer *r, const SDL_FRect *dst, int moved);
void cube_view(int n);                          /* Blick: 0 schraeg, 1 von vorn, 2 von der Seite, 3 von oben */
void cube_wheel(int n);
#endif
#endif

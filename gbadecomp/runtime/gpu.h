/* Kanten glaetten auf dem Grafikchip, fuer Geraete, deren Prozessor das nicht schafft (RG350M) */
#ifndef GPU_H
#define GPU_H
#include <SDL.h>
#include "gba.h"
#ifdef HANDHELD
int gpu_start(SDL_Renderer *r);                 /* 0: geht hier nicht, dann zeichnet SDL wie ueberall */
/* px: Bild in 240 x 160, Rot im untersten Byte, im obersten die Ecken (video_corners); Zeilen from bis to sind neu. dst: wohin auf dem Bildschirm */
void gpu_picture(SDL_Renderer *r, const u32 *px, int from, int to, const SDL_FRect *dst);
void gpu_flush(SDL_Renderer *r);             /* vor SDL_RenderPresent */
extern int gpu_on;
#else
enum { gpu_on = 0 };
static inline int gpu_start(SDL_Renderer *r) { (void)r; return 0; }
static inline void gpu_picture(SDL_Renderer *r, const u32 *px, int from, int to, const SDL_FRect *dst) { (void)r; (void)px; (void)from; (void)to; (void)dst; }
#endif
#endif

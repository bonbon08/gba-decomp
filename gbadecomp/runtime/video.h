#ifndef VIDEO_H
#define VIDEO_H
#include "gba.h"
extern int smooth, lcd, raster, blend;  /* Kantenglaettung 0/2/4/8/16, blasse Farben, Bildpunktraster, Farbverlaeufe */
extern int red_low;                      /* Rot im untersten Byte statt Blau: das Format, das der Grafiktreiber ohne Umrechnen nimmt */
extern int video_corners;                /* je Punkt die Ecken, die der Grafikchip abschneiden soll, ins oberste Byte schreiben (gpu.c) */
void video_image(u32 **out, int *w, int *h);
void everybody(void (*f)(void));         /* auf allen Kernen zugleich */
extern int hd_limit;                     /* mehr Bildpunkte je Punkt kann das Fenster nicht zeigen */
extern u8 screen_fine[SCREEN_H];
int video_changed(int *from, int *to);   /* Zeilen, die seit dem vorigen Aufruf von video_image neu sind */
extern int no_picture;                   /* Rechner zu langsam: dieses Bild nicht zeichnen */
#endif

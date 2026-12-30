#ifndef VIDEO_H
#define VIDEO_H
#include "gba.h"
extern int smooth, lcd, raster, blend;  /* Kantenglaettung 0/2/4/8/16, blasse Farben, Bildpunktraster, Farbverlaeufe */
void video_image(u32 **out, int *w, int *h);
extern int no_picture;                   /* Rechner zu langsam: dieses Bild nicht zeichnen */
#endif

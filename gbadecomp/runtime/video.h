#ifndef VIDEO_H
#define VIDEO_H
#include "gba.h"
extern int smooth, lcd, raster;
void video_image(u32 **out, int *w, int *h);
#endif

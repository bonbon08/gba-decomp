/* ZIP lesen (gespeichert und Deflate) und schreiben (nur gespeichert), ohne fremde Bibliothek */
#ifndef ZIP_H
#define ZIP_H
#include <stddef.h>
#include <stdio.h>
#include "gba.h"
typedef struct { char name[256]; u8 *data; size_t size; } ZipFile;
typedef struct { ZipFile *file; int n; } Zip;
typedef struct { FILE *f; u8 *dir; size_t dir_size; int n, ok; } ZipOut;
const char *zip_read(const char *path, Zip *z);         /* alles in den Speicher; liefert 0 oder den Grund */
void zip_free(Zip *z);
const ZipFile *zip_find(const Zip *z, const char *name);
int zip_begin(ZipOut *o, const char *path);
void zip_add(ZipOut *o, const char *name, const u8 *data, size_t size);
int zip_end(ZipOut *o);
#endif

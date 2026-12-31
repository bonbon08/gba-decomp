/* Was sich zwischen den Geraeten unterscheidet (platform.c). HANDHELD: Geraet ohne Tastatur, NO_LEARN: ohne eigenen Uebersetzer */
#ifndef PLATFORM_H
#define PLATFORM_H
#include <stdio.h>
void platform_start(int argc, char **argv);
void platform_end(void);
int platform_again(char **argv);             /* Programm noch einmal beginnen; kehrt nur zurueck, wenn es nicht geht */
unsigned platform_address(void);             /* eigene IPv4-Adresse in Netzfolge, wo es kein getifaddrs gibt */
void platform_window(int *w, int *h);          /* Groesse des Fensters beim Start */
int platform_lock(int file);                  /* 0: ein anderes Programm haelt diese Datei */
int file_replace(const char *from, const char *to);     /* rename(), das auch auf FAT eine vorhandene Datei ersetzt */
#endif

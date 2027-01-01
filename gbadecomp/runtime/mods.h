/* Mods und Umzug von Spielstaenden (mods.c, saves.c); Beschreibung in docs/MODS.md */
#ifndef MODS_H
#define MODS_H
#include "gba.h"
#define MODS 32
typedef struct { char dir[80], name[60], info[160]; int on, built_in; const char *problem; } Mod;      /* built_in: steckt im Programm, hat keinen Ordner */
extern Mod mods[MODS];
extern int n_mods;
void mods_scan(void);                        /* Mod-Ordner des Spiels lesen */
int mods_active(void);
void mods_toggle(int i);                     /* merkt sich die Wahl; wirkt nach dem Neuladen */
const char *mod_load(const char *dir);       /* nach recomp_init, vor dem Start des Spiels */
void mods_load(void);                        /* alle eingeschalteten */
void mods_frame(void);                       /* einmal je Bild: Speicheraenderungen */
const char *mod_install(const char *path, char *name, int max);     /* Ordner oder ZIP; 0 oder der Grund */
extern u64 mods_hash;                        /* Netzwerkspiel: alle brauchen dieselben Mods */
/* Spielstaende */
const char *saves_export(const char *path);
const char *saves_import(const char *path, char *what, int max);
void export_folder(char *out, int max);
void short_name(char *out, int max);           /* Name des Spiels fuer Dateien */
int saves_default_path(char *out, int max);  /* im Ordner fuer Downloads */
int saves_find(char list[][256], int most);  /* passende Dateien dort, neueste zuerst */
int is_saves(const char *path);
#endif

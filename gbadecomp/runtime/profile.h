#ifndef PROFILE_H
#define PROFILE_H
/* Angaben zum Spiel aus gbadecomp/profiles, leer: unbekannt */
typedef struct { char name[80], info[240]; } Game;
extern Game game;
int profile_load(const char *path);
void profile_frame(void);               /* Regeln anwenden: druecken, Hinweis */
void profile_reset(void);
enum { PROFILE_COUNTERS = 33 };
void profile_counters(int *v, int set); /* Stand der Regeln, fuers Netzwerkspiel */
const char *profile_hint(void);
extern unsigned short auto_keys;
#endif

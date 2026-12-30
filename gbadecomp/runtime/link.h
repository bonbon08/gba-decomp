/* Linkkabel: zwei bis vier GBAs, jeder in einem eigenen Programm, verbunden ueber TCP */
#ifndef LINK_H
#define LINK_H
#include "gba.h"
enum { LINK_OFF, LINK_WAITING, LINK_JOINING, LINK_ON };
#define LINK_MAX 4
extern int link_state, link_port, link_id, link_players;
extern int link_wanted;                 /* so viele GBAs sollen es werden, der eigene mitgezaehlt */
extern int (*link_idle)(void);          /* wird beim Warten gerufen; 1: abbrechen */
int link_host(int players);
int link_join(const char *address);
void link_leave(void);
void link_poll(void);                   /* einmal je Bild: Verbindungen annehmen und aufbauen */
const char *link_message(void);         /* einmalige Meldung oder 0 */
typedef struct { char address[64], title[40]; int players, wanted; } LinkGame;
int link_search(LinkGame *out, int max);        /* sucht wartende GBAs im eigenen Netz */
void link_search_end(void);
/* Seite des GBA, gerufen aus io.c */
u32 link_status(u32 cnt);
void link_control(u32 v);
void link_event(void);
void link_rebase(void);
/* Zwei Fenster desselben Spiels auf einem Rechner brauchen getrennte Spielstaende */
const char *save_base(void);            /* Kennung des Moduls, beim zweiten Fenster mit "-2" */
extern int save_seat;
#endif

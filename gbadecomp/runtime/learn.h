/* Weiterlernen im fertigen Spiel, siehe gbadecomp/nachbau.py */
#ifndef LEARN_H
#define LEARN_H
int learn_needed(void);              /* liegt etwas vor, das noch nicht eingebaut ist? */
int learn_build(void);               /* startet den Einbau als eigenen Prozess */
int learn_poll(char *text, int max); /* 1, solange er laeuft; text: letzte Meldung */
void learn_stop(void);
int learn_load(void);                /* laedt die eingebauten Teile; liefert ihre Zahl */
void learn_begin(void);              /* ab jetzt mitschreiben, was der Interpreter ausfuehrt */
void learn_tick(void);               /* einmal je Bild: ab und zu sichern */
void learn_save(void);
#endif

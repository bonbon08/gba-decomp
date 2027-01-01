/* Umgebung des uebersetzten Codes */
#include "cpu.h"
#define r0 c->r[0]
#define r1 c->r[1]
#define r2 c->r[2]
#define r3 c->r[3]
#define r4 c->r[4]
#define r5 c->r[5]
#define r6 c->r[6]
#define r7 c->r[7]
#define r8 c->r[8]
#define r9 c->r[9]
#define r10 c->r[10]
#define r11 c->r[11]
#define r12 c->r[12]
#define sp c->r[13]
#define lr c->r[14]
#define T(n) c->left -= (n) * c->fs                 /* n Befehle holen */
#define WAIT(n) c->left -= (n)
/* Jeder genommene Sprung ist eine Stelle, an der Ereignisse eintreten duerfen; genauso haelt es der Interpreter */
#define GOTO(to, label) do { c->left -= c->fj; if (UNLIKELY(c->left <= 0)) { c->pc = to; return; } goto label; } while (0)
/* Kurze Schleife, die nur liest und auf ein Ereignis wartet: jede Runde gleicht der vorigen, also alle bis auf die letzte in einem Schritt.
   Danach steht alles so da, als waere jede einzeln gelaufen. idle: Takte bei der vorigen Runde, 0: noch keine */
#define IDLE(to, label) do { \
        c->left -= c->fj; \
        if (UNLIKELY(c->left <= 0)) { c->pc = to; return; } \
        if (idle > c->left && !time_read) c->left -= (c->left - 1) / (idle - c->left) * (idle - c->left); \
        idle = c->left; time_read = 0; \
        goto label; \
    } while (0)
#define LEAVE(to) do { c->left -= c->fj; c->pc = to; return; } while (0)
#define LEAVE_X(to) do { u32 x_ = (to); c->t = x_ & 1; c->left -= c->fj; c->pc = x_ & (x_ & 1 ? ~1u : ~3u); return; } while (0)
#define SWI(n, back) do { c->left -= c->fj; c->pc = back; swi(c, n); return; } while (0)
#define LIT(v) (c->left -= c->lit, (u32)(v))         /* Konstante aus dem Modul */
#define FALL(to) do { c->pc = to; c->fall = 1; return; } while (0)
#define EXEC(a, op) do { c->pc = a; arm_exec(c, op); } while (0)
/* Befehl, der vielleicht springt: dann ist hier Schluss */
#define EXEC_J(a, op) do { c->jumped = 0; EXEC(a, op); if (c->jumped) return; } while (0)

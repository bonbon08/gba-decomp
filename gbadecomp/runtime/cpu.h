/* Rechenwerk: gemeinsam fuer Interpreter und uebersetzten Code */
#ifndef CPU_H
#define CPU_H
#include "gba.h"
#define AI static inline __attribute__((always_inline))
AI u32 nz(Cpu *c, u32 x) { c->nf = c->zf = x; return x; }
AI u32 ror(u32 x, u32 n) { n &= 31; return n ? x >> n | x << (32 - n) : x; }
AI u32 adds(Cpu *c, u32 a, u32 b) { u32 x = a + b; c->cf = x < a; c->vf = (~(a ^ b) & (a ^ x)) >> 31; return nz(c, x); }
AI u32 subs(Cpu *c, u32 a, u32 b) { u32 x = a - b; c->cf = a >= b; c->vf = ((a ^ b) & (a ^ x)) >> 31; return nz(c, x); }
AI u32 adcs(Cpu *c, u32 a, u32 b) { u64 w = (u64)a + b + c->cf; u32 x = w; c->cf = w >> 32; c->vf = (~(a ^ b) & (a ^ x)) >> 31; return nz(c, x); }
AI u32 sbcs(Cpu *c, u32 a, u32 b) { u32 x = a - b - !c->cf; c->cf = (u64)a >= (u64)b + !c->cf; c->vf = ((a ^ b) & (a ^ x)) >> 31; return nz(c, x); }
/* Verschieben um Registerinhalt; die Fassungen mit s setzen den Uebertrag */
AI u32 lsl(u32 x, u32 n) { n &= 255; return n < 32 ? x << n : 0; }
AI u32 lsr(u32 x, u32 n) { n &= 255; return n < 32 ? x >> n : 0; }
AI u32 asr(u32 x, u32 n) { n &= 255; return (i32)x >> (n < 32 ? n : 31); }
AI u32 lsls(Cpu *c, u32 x, u32 n) { n &= 255; if (n) c->cf = n <= 32 ? x >> (32 - n) & 1 : 0; return lsl(x, n); }
AI u32 lsrs(Cpu *c, u32 x, u32 n) { n &= 255; if (n) c->cf = n <= 32 ? x >> (n - 1) & 1 : 0; return lsr(x, n); }
AI u32 asrs(Cpu *c, u32 x, u32 n) { n &= 255; if (n) c->cf = (i32)x >> (n < 32 ? n - 1 : 31) & 1; return asr(x, n); }
AI u32 rors(Cpu *c, u32 x, u32 n) { n &= 255; if (n) { x = ror(x, n); c->cf = x >> 31; } return x; }
AI u32 rrx(Cpu *c, u32 x) { return x >> 1 | c->cf << 31; }
AI u32 rrxs(Cpu *c, u32 x) { u32 y = x >> 1 | c->cf << 31; c->cf = x & 1; return y; }
/* Dauer einer Multiplikation haengt vom zweiten Faktor ab */
AI i32 mul_time(u32 x) { u32 y = x ^ (u32)((i32)x >> 31); return y < 0x100 ? 1 : y < 0x10000 ? 2 : y < 0x1000000 ? 3 : 4; }
AI i32 umul_time(u32 x) { return x < 0x100 ? 1 : x < 0x10000 ? 2 : x < 0x1000000 ? 3 : 4; }
#define EQ (!c->zf)
#define NE (c->zf != 0)
#define CS (c->cf)
#define CC (!c->cf)
#define MI (c->nf >> 31)
#define PL (!(c->nf >> 31))
#define VS (c->vf)
#define VC (!c->vf)
#define HI (c->cf && c->zf)
#define LS (!c->cf || !c->zf)
#define GE (c->nf >> 31 == c->vf)
#define LT (c->nf >> 31 != c->vf)
#define GT (c->zf && c->nf >> 31 == c->vf)
#define LE (!c->zf || c->nf >> 31 != c->vf)

u32 get_cpsr(Cpu *c);
void set_cpsr(Cpu *c, u32 v);
void set_mode(Cpu *c, u32 mode);
void exception(Cpu *c, u32 mode, u32 ret, u32 vector);
void arm_exec(Cpu *c, u32 op);          /* c->pc = Adresse des Befehls */
void thumb_exec(Cpu *c, u32 op);
void ldm(Cpu *c, u32 a, u32 list);      /* aufsteigend ab a, ohne pc */
void stm(Cpu *c, u32 a, u32 list);
u32 ldm_pc(Cpu *c, u32 a, u32 list);    /* mit pc, liefert das Ziel */
void jump(Cpu *c, u32 to);              /* Thumb-Zustand bleibt */
void jump_x(Cpu *c, u32 to);            /* Bit 0 waehlt Thumb */
#endif

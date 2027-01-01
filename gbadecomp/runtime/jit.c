/* Weiterlernen auf Geraeten ohne Compiler (RG350M): was der Interpreter mehrmals ausfuehrt, wird sofort zu MIPS-Befehlen.
 * Haeufige Befehle stehen direkt da, alle anderen rufen den Interpreter fuer genau diesen Befehl. Werte und Takte sind dieselben wie dort.
 * Das Ergebnis ist ein Stueck wie jedes andere in recomp.c, samt Vergleich der Bytes, falls es im Arbeitsspeicher liegt. */
#include "cpu.h"
#include "recomp.h"
int jit_on;
u32 jit_made;
#if defined(__mips__) && defined(__MIPSEL__) && __mips_isa_rev >= 2 && _MIPS_SIM == _ABIO32
#include <stddef.h>
#include <stdlib.h>
#include <sys/cachectl.h>
#include <sys/mman.h>

enum { MOST = 64, ROOM = 4 << 20, SPARE = 16384 };      /* Befehle je Stueck; Platz insgesamt; so viel braucht ein Stueck hoechstens */
enum { ZERO, AT, V0, V1, A0, A1, A2, A3, T0, T1, T2, T3, T4, T5, T6, T7, S0, T9 = 25, SP = 29, RA = 31 };
enum { Z = 1, C = 2, V = 4, ALL = 7 };
static u32 *base, *o;

/* -- Maschinenbefehle -- */
#define R3(f, d, s, t) (*o++ = (u32)(s) << 21 | (t) << 16 | (d) << 11 | (f))
#define IM(op, t, s, v) (*o++ = (u32)(op) << 26 | (s) << 21 | (t) << 16 | ((v) & 0xFFFF))
#define SH(f, d, t, n) (*o++ = (u32)(t) << 16 | (d) << 11 | (n) << 6 | (f))
#define ADDU(d, s, t) R3(0x21, d, s, t)
#define SUBU(d, s, t) R3(0x23, d, s, t)
#define AND(d, s, t) R3(0x24, d, s, t)
#define OR(d, s, t) R3(0x25, d, s, t)
#define XOR(d, s, t) R3(0x26, d, s, t)
#define NOR(d, s, t) R3(0x27, d, s, t)
#define SLTU(d, s, t) R3(0x2B, d, s, t)
#define ADDIU(t, s, v) IM(9, t, s, v)
#define XORI(t, s, v) IM(14, t, s, v)
#define LW(t, off) IM(35, t, S0, off)
#define SW(t, off) IM(43, t, S0, off)
#define REG(n) (int)(offsetof(Cpu, r) + 4 * (n))
#define AT_(f) (int)offsetof(Cpu, f)
static void li(int r, u32 v) {
    if (v < 0x10000) IM(13, r, ZERO, v);
    else if ((i32)v < 0 && (i32)v >= -32768) ADDIU(r, ZERO, v);
    else { IM(15, r, 0, v >> 16); if (v & 0xFFFF) IM(13, r, r, v); }
}
static void bit(int d, int s, int n) { *o++ = 0x7C000000u | s << 21 | d << 16 | n << 6; }       /* ein Bit herausziehen */
static void call(const void *f) { li(T9, (u32)(size_t)f); *o++ = T9 << 21 | RA << 11 | 9; ADDU(A0, S0, ZERO); }
static u32 *branch(int op, int s, int t) { IM(op, t, s, 0); *o++ = 0; return o - 2; }           /* Ziel folgt mit land() */
static void land(u32 *b, u32 *to) { *b = (*b & 0xFFFF0000) | ((to - b - 1) & 0xFFFF); }
static void leave(void) { *o++ = 0x8FBF001C; *o++ = 0x8FB00018; *o++ = RA << 21 | 8; ADDIU(SP, SP, 32); }

/* -- Bausteine -- */
static u32 pending;                          /* geholte Befehle, deren Takte noch nicht abgezogen sind */
static void ticks(int jump) {                /* danach steht der neue Rest in T0 */
    if (!pending && !jump) return;
    LW(T0, AT_(left));
    if (pending) {
        LW(T1, AT_(fs));
        if (pending > 1) { li(T2, pending); *o++ = 0x70000002u | T1 << 21 | T2 << 16 | T1 << 11; }
        SUBU(T0, T0, T1);
    }
    if (jump) { LW(T1, AT_(fj)); SUBU(T0, T0, T1); }
    SW(T0, AT_(left));
    pending = 0;
}
static void exec(u32 pc, u32 op, int t) {    /* ein Befehl im Interpreter */
    ticks(0);
    li(T0, pc); SW(T0, AT_(pc));
    li(A1, op);
    call(t ? (void *)thumb_exec : (void *)arm_exec);
}
static void out(u32 to) { li(T1, to); SW(T1, AT_(pc)); leave(); }
static void go(u32 to, u32 *here) {          /* genommener Sprung; here: Ziel liegt schon in diesem Stueck */
    ticks(1);
    if (here) { u32 *b = branch(6, T0, 0); land(branch(4, ZERO, ZERO), here); land(b, o); }
    out(to);
}
static void fall(u32 to) { ticks(0); li(T0, 1); SW(T0, AT_(fall)); out(to); }
static void put(int rd, int x, u32 need) { if (need & Z) { SW(x, AT_(nf)); SW(x, AT_(zf)); } if (rd >= 0) SW(x, REG(rd)); }
static void sum(int rd, int a, int b, int minus, u32 need) {
    if (minus) SUBU(T2, a, b); else ADDU(T2, a, b);
    if (need & C) { if (minus) { SLTU(T3, a, b); XORI(T3, T3, 1); } else SLTU(T3, T2, a); SW(T3, AT_(cf)); }
    if (need & V) { XOR(T4, a, b); if (!minus) NOR(T4, T4, ZERO); XOR(T5, a, T2); AND(T4, T4, T5); SH(2, T4, T4, 31); SW(T4, AT_(vf)); }
    put(rd, T2, need);
}
static void test(u32 cc) {                   /* T0 != 0: Bedingung erfuellt */
    switch (cc >> 1) {
    case 0: LW(T0, AT_(zf)); if (!(cc & 1)) IM(11, T0, T0, 1); return;
    case 1: LW(T0, AT_(cf)); break;
    case 2: LW(T0, AT_(nf)); SH(2, T0, T0, 31); break;
    case 3: LW(T0, AT_(vf)); break;
    case 4: LW(T0, AT_(cf)); LW(T1, AT_(zf)); SLTU(T1, ZERO, T1); AND(T0, T0, T1); break;
    case 5: case 6:
        LW(T0, AT_(nf)); SH(2, T0, T0, 31); LW(T1, AT_(vf)); XOR(T0, T0, T1); XORI(T0, T0, 1);
        if (cc >> 1 == 6) { LW(T1, AT_(zf)); SLTU(T1, ZERO, T1); AND(T0, T0, T1); }
    }
    if (cc & 1) XORI(T0, T0, 1);
}

/* -- Thumb. liefert 0, wenn der Interpreter den Befehl uebernehmen soll -- */
static u32 sets_thumb(u32 op) {              /* geaenderte Flags der Befehle, die hier direkt entstehen; ~0: Interpreter */
    u32 top = op >> 11, k = op >> 6 & 15;
    if (top < 3) return top || op >> 6 & 31 ? Z | C : Z;
    if (top == 3 || (top > 4 && top < 8)) return ALL;
    if (top == 4) return Z;
    if (top == 8) {
        if (op >> 10 & 1) return (op >> 8 & 3) == 3 || (op >> 3 & 15) == 15 || ((op & 7) | (op >> 4 & 8)) == 15 ? ~0u : (op >> 8 & 3) == 1 ? ALL : 0;
        return k == 0 || k == 1 || k == 8 || k == 12 || k >= 14 ? Z : k >= 9 && k <= 11 ? ALL : ~0u;
    }
    return top < 22 || (op & 0xFF00) == 0xB000 ? 0 : ~0u;
}
static void move_thumb(u32 op, u32 pc, u32 need, int in_ram) {
    static const void *const by_reg[8] = {st32, st16, st8, lds8, ld32, ld16, ld8, lds16}, *const by_imm[6] = {st32, ld32, st8, ld8, st16, ld16};
    int d = op & 7, s = op >> 3 & 7, n = op >> 6 & 31, b = op >> 8 & 7, top = op >> 11, load, rd = d;
    u32 k = op & 255;
    const void *f;
    switch (top) {
    case 0: case 1: case 2:
        LW(T0, REG(s));
        if (top && !n) n = 32;
        if (need & C && n) { bit(T3, T0, top ? n - 1 : 32 - n); SW(T3, AT_(cf)); }
        if (top == 1 && n == 32) ADDU(T2, ZERO, ZERO); else SH(top ? top + 1 : 0, T2, T0, n > 31 ? 31 : n);
        put(d, T2, need); return;
    case 3:
        LW(T0, REG(s));
        if (op >> 10 & 1) li(T1, op >> 6 & 7); else LW(T1, REG(op >> 6 & 7));
        sum(d, T0, T1, op >> 9 & 1, need); return;
    case 4: li(T2, k); put(b, T2, need); return;
    case 5: case 6: case 7: LW(T0, REG(b)); li(T1, k); sum(top == 5 ? -1 : b, T0, T1, top != 6, need); return;
    case 8:
        if (op >> 10 & 1) {
            d |= op >> 4 & 8; s = op >> 3 & 15; k = op >> 8 & 3;
            LW(T1, REG(s));
            if (k == 2) { SW(T1, REG(d)); return; }
            LW(T0, REG(d));
            sum(k ? -1 : d, T0, T1, k, k ? need : 0); return;
        }
        LW(T1, REG(s));
        k = op >> 6 & 15;
        if (k == 9) ADDU(T0, ZERO, ZERO); else if (k != 15) LW(T0, REG(d));
        if (k >= 9 && k <= 11) { sum(k == 9 ? d : -1, T0, T1, k != 11, need); return; }
        if (k == 0 || k == 8) AND(T2, T0, T1); else if (k == 1) XOR(T2, T0, T1); else if (k == 12) OR(T2, T0, T1);
        else { NOR(T2, T1, ZERO); if (k == 14) AND(T2, T0, T2); }
        put(k == 8 ? -1 : d, T2, need); return;
    case 9:
        k = ((pc + 4) & ~3u) + k * 4; rd = b;
        if (!in_ram) { LW(T0, AT_(left)); LW(T1, AT_(lit)); SUBU(T0, T0, T1); SW(T0, AT_(left)); li(T2, rd32(k)); SW(T2, REG(rd)); return; }
        ticks(0); li(A1, k); f = ld32; load = 1; break;
    case 10: case 11:
        k = op >> 9 & 7; f = by_reg[k]; load = k > 2;
        ticks(0); LW(T0, REG(s)); LW(T1, REG(op >> 6 & 7)); ADDU(A1, T0, T1); break;
    case 12: case 13: case 14: case 15: case 16: case 17:
        f = by_imm[top - 12]; load = top & 1;
        ticks(0); LW(A1, REG(s)); if (n) ADDIU(A1, A1, n * (top < 14 ? 4 : top < 16 ? 1 : 2)); break;
    case 18: case 19: rd = b; f = top & 1 ? ld32 : st32; load = top & 1; ticks(0); LW(A1, REG(13)); ADDIU(A1, A1, k * 4); break;
    case 20: li(T2, ((pc + 4) & ~3u) + k * 4); SW(T2, REG(b)); return;
    case 21: LW(T0, REG(13)); ADDIU(T2, T0, k * 4); SW(T2, REG(b)); return;
    default: LW(T0, REG(13)); ADDIU(T2, T0, op & 128 ? -(int)(op & 127) * 4 : (int)(op & 127) * 4); SW(T2, REG(13)); return;
    }
    if (!load) LW(A2, REG(rd));
    call(f);
    if (load) SW(V0, REG(rd));
}

/* -- ARM: Rechnen ohne Registerschub, einfache Speicherzugriffe -- */
static int simple_arm(u32 op) {              /* 1: Rechnen, 2: Speicher, 0: Interpreter */
    u32 g = op >> 25 & 7, rd = op >> 12 & 15, rm = op & 15, n = op >> 7 & 31, k = op >> 5 & 3, code = op >> 21 & 15, s = op >> 20 & 1;
    if (op >> 28 == 15 || (rd == 15 && !(g < 2 && code >= 8 && code < 12))) return 0;
    if (g == 0 && (op & 0x90) == 0x90) return k && (op >> 22 & 1 || rm != 15) && (s || k == 1) ? 2 : 0;
    if (g < 2) {
        if ((op & 0x01900000) == 0x01000000 || (code >= 5 && code <= 7)) return 0;
        int logic = code < 2 || code == 8 || code == 9 || code >= 12;
        if (g) return !(s && logic && op >> 8 & 15);
        if (op >> 4 & 1 || rm == 15 || (k == 3 && !n)) return 0;
        return !(s && logic && (n || k));
    }
    if (g == 2) return 2;
    return g == 3 && !(op >> 4 & 1) && rm != 15 && (k != 3 || n) ? 2 : 0;
}
static u32 sets_arm(u32 op) { u32 code = op >> 21 & 15; return simple_arm(op) != 1 || !(op >> 20 & 1) ? 0 : code < 2 || code == 8 || code == 9 || code >= 12 ? Z : ALL; }
static void get(int t, u32 r, u32 pc) { if (r == 15) li(t, pc + 8); else LW(t, REG(r)); }
static void shifted(int t, u32 op) {
    u32 k = op >> 5 & 3, n = op >> 7 & 31;
    LW(t, REG(op & 15));
    if (k == 1 && !n) { ADDU(t, ZERO, ZERO); return; }
    if (k == 2 && !n) n = 31;
    if (n) *o++ = (u32)t << 16 | t << 11 | n << 6 | (k == 3 ? 1u << 21 | 2 : k ? k + 1 : 0);
}
static void move_arm(u32 op, u32 pc, u32 need) {
    u32 g = op >> 25 & 7, rd = op >> 12 & 15, rn = op >> 16 & 15, code = op >> 21 & 15;
    if (simple_arm(op) == 1) {
        int keep = code >= 8 && code < 12 ? -1 : (int)rd;
        if (g) li(T1, ror(op & 255, op >> 7 & 30)); else shifted(T1, op);
        if (code != 13 && code != 15) get(T0, rn, pc);
        switch (code) {
        case 2: case 10: sum(keep, T0, T1, 1, need); return;
        case 3: sum(keep, T1, T0, 1, need); return;
        case 4: case 11: sum(keep, T0, T1, 0, need); return;
        case 0: case 8: AND(T2, T0, T1); break;
        case 1: case 9: XOR(T2, T0, T1); break;
        case 12: OR(T2, T0, T1); break;
        case 13: ADDU(T2, T1, ZERO); break;
        case 14: NOR(T1, T1, ZERO); AND(T2, T0, T1); break;
        default: NOR(T2, T1, ZERO);
        }
        put(keep, T2, need); return;
    }
    u32 kind = op >> 5 & 3, load = op >> 20 & 1, pre = op >> 24 & 1, back = !pre || op >> 21 & 1;
    const void *f;
    get(T0, rn, pc);
    if (g == 0) {
        if (op >> 22 & 1) li(T1, (op >> 4 & 0xF0) | (op & 15)); else LW(T1, REG(op & 15));
        f = !load ? (void *)st16 : kind == 1 ? (void *)ld16 : kind == 2 ? (void *)lds8 : (void *)lds16;
    } else {
        if (g == 3) shifted(T1, op); else li(T1, op & 0xFFF);
        f = op >> 22 & 1 ? load ? (void *)ld8 : (void *)st8 : load ? (void *)ld32 : (void *)st32;
    }
    if (op >> 23 & 1) ADDU(T2, T0, T1); else SUBU(T2, T0, T1);
    ADDU(A1, pre ? T2 : T0, ZERO);
    if (back) *o++ = 0xAFA00010u | T2 << 16;                    /* auf den Stapel, bis der Zugriff vorbei ist */
    if (!load) LW(A2, REG(rd));
    call(f);
    if (back) { *o++ = 0x8FA00010u | T2 << 16; SW(T2, REG(rn)); }
    if (load) SW(V0, REG(rd));
}

/* -- Ein Stueck ab pc -- */
static int ends(u32 op, u32 after, int t) {  /* 0: weiter, 1: hier ist immer Schluss, 2: vielleicht ein Sprung, 3: Sprung mit festem Ziel */
    if (t) {
        u32 top = op >> 11;
        if (top == 26 || top == 27) return (op >> 8 & 15) < 14 ? 3 : 1;
        if (top == 28 || (top == 30 && after >> 11 == 31)) return 3;
        if (top == 29 || top == 31 || (op & 0xFF00) == 0xBD00) return 1;
        if (top == 8 && op >> 10 & 1) return (op >> 8 & 3) == 3 || (((op & 7) | (op >> 4 & 8)) == 15 && (op >> 8 & 3) != 1);
        return top >= 22 && top < 26 && !((op & 0xF00) == 0 && top < 24) && !((op & 0x600) == 0x400 && top < 24 && op & 0x1FF) && !(top > 23 && op & 255);
    }
    u32 g = op >> 25 & 7, rd = op >> 12 & 15;
    if (g == 5) return op >> 28 == 15 ? 1 : 3;
    if (g > 5 || op >> 28 == 15) return op >> 28 == 14 ? 1 : 2;
    int may = g == 4 ? op >> 20 & 1 && op >> 15 & 1 : rd == 15 || (op & 0x0FFFFFF0) == 0x012FFF10 || !(op & 0xFFFF) || (g == 3 && op >> 4 & 1) || (g == 0 && (op & 0x90) == 0x90);
    if (!may) return 0;
    int sure = (op & 0x0FFFFFF0) == 0x012FFF10 || g == 4 || (g < 2 && rd == 15 && (g || (op & 0x90) != 0x90) && (op & 0x01900000) != 0x01000000) || (g > 1 && rd == 15 && op >> 20 & 1 && !(g == 3 && op >> 4 & 1));
    return sure && op >> 28 == 14 ? 1 : 2;      /* dahinter liegen oft Daten: die sollen nicht als Code gelten */
}
static int make(u32 pc, int t) {
    u32 ops[MOST], after[MOST], kind[MOST], need[MOST], size = t ? 2 : 4, a = pc;
    u32 *at[MOST];
    int n = 0, in_ram = pc >> 24 < 8;
    u8 target[MOST + 1] = {0};
    for (; n < MOST; n++, a += size) {
        if (a >> 24 != pc >> 24) break;
        ops[n] = t ? rd16(a) : rd32(a);
        after[n] = t ? rd16(a + 2) : 0;
        kind[n] = ends(ops[n], after[n], t);
        if (kind[n] == 1 || (kind[n] == 3 && (t ? ops[n] >> 12 != 13 : ops[n] >> 28 == 14))) { n++; break; }
    }
#define TO(i) (t ? pc + (i) * 2 + 4 + (ops[i] >> 12 == 13 ? (u32)((i32)(ops[i] << 24) >> 23) : ops[i] >> 11 == 28 ? (u32)((i32)(ops[i] << 21) >> 20) : (u32)((i32)(ops[i] << 21) >> 9) + (after[i] & 0x7FF) * 2) \
                 : pc + (i) * 4 + 8 + (u32)((i32)(ops[i] << 8) >> 6))
    for (int i = 0; i < n; i++) if (kind[i] == 3 && TO(i) >= pc && TO(i) < pc + i * size) target[(TO(i) - pc) / size] = 1;
    u32 live = ALL;
    for (int i = n - 1; i >= 0; i--) {                          /* welche Flags werden danach noch gebraucht? */
        u32 s = t ? sets_thumb(ops[i]) : simple_arm(ops[i]) ? sets_arm(ops[i]) : ~0u;
        if (kind[i] || s == ~0u) { live = ALL; need[i] = ALL; continue; }
        need[i] = s & live;
        if (t || ops[i] >> 28 == 14) live &= ~s; else live = ALL;
        if (target[i]) live = ALL;
    }
    u32 *start = o;
    ADDIU(SP, SP, -32); *o++ = 0xAFBF001C; *o++ = 0xAFB00018; ADDU(S0, A0, ZERO);
    pending = 0;
    int done = 0;
    for (int i = 0; i < n; i++) {
        u32 op = ops[i], here = pc + i * size, cc = t ? 14 : op >> 28;
        if (target[i]) ticks(0);
        at[i] = o;
        pending++;
        if (kind[i] == 3) {
            u32 to = TO(i), *back = to >= pc && to <= here ? at[(to - pc) / size] : 0, *skip = 0;
            int link = t ? op >> 11 == 30 : op >> 24 & 1;
            if (t && op >> 12 == 13) cc = op >> 8 & 15;
            if (t && link) pending++;
            ticks(0);
            if (cc != 14) { test(cc); skip = branch(4, T0, ZERO); }
            if (link) { li(T1, t ? (here + 4) | 1 : here + 4); SW(T1, REG(14)); back = 0; }
            go(to, back);
            if (skip) land(skip, o); else done = 1;
        } else if (kind[i]) {
            ticks(0);
            SW(ZERO, AT_(jumped));
            exec(here, op, t);
            LW(T0, AT_(jumped));
            u32 *skip = branch(4, T0, ZERO);
            leave();
            land(skip, o);
            if (kind[i] == 1) { fall(here + size); done = 1; }
        } else if (t ? sets_thumb(op) == ~0u : !simple_arm(op)) exec(here, op, t);
        else if (t) move_thumb(op, here, need[i], in_ram);
        else {
            u32 *skip = 0;
            if (simple_arm(op) == 2) ticks(0);
            if (cc != 14) { test(cc); skip = branch(4, T0, ZERO); }
            move_arm(op, here, need[i]);
            if (skip) land(skip, o);
        }
    }
    if (!done) fall(pc + n * size);
    u32 bytes = n * size + (t && n && kind[n - 1] == 3 && ops[n - 1] >> 11 == 30 ? 2 : 0);
    u8 *copy = 0;
    if (in_ram) {
        u8 *now = ram_at(pc, bytes);
        if (!now || !(copy = malloc(bytes))) { o = start; return 0; }
        memcpy(copy, now, bytes);
    }
    cacheflush(start, (char *)o - (char *)start, BCACHE);
    if (!recomp_one((Chunk){pc, pc + bytes, (void (*)(Cpu *, u32))start, copy}, pc | t)) { free(copy); o = start; return 0; }
    jit_made++;
    return 1;
}
/* 1: ab jetzt gibt es ein Stueck fuer c->pc */
int jit_try(Cpu *c) {
    enum { SLOTS = 4096, HOT = 3, AGAIN = 12 };
    static u8 heat[SLOTS], made[SLOTS];                         /* made: Code, der sich dauernd aendert, bleibt beim Interpreter */
    u32 pc = c->pc, h = (pc >> 1 ^ pc >> 13) % SLOTS, where = pc >> 24;
    if ((where != 2 && where != 3 && where != 8 && where != 9) || made[h] >= AGAIN || ++heat[h] < HOT) return 0;
    heat[h] = 0;
    if (where < 4) pc = where << 24 | (pc & (where == 2 ? 0x3FFFF : 0x7FFF));
    if (pc != c->pc) return 0;
    if (!base) {
        base = mmap(0, ROOM, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) { base = 0; jit_on = 0; return 0; }
        o = base;
    }
    if ((char *)o + SPARE > (char *)base + ROOM) { jit_on = 0; return 0; }
    made[h]++;
    return make(pc, c->t);
}
#else
int jit_try(Cpu *c) { (void)c; return 0; }
#endif

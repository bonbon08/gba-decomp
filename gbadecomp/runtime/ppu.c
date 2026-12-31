/* Bildaufbau zeilenweise. Gedrehte und gestreckte Ebenen und Figuren entstehen auf Wunsch in hoeherer Aufloesung. */
#include <stdatomic.h>
#include "gba.h"
#include "pack.h"
#include "video.h"
#define IO(a) m.io[(a) >> 1]
#define CLEAR 0x8000u
#define MAXW (SCREEN_W * MAX_HD)
int hd = 1, screen_hd = 1, hd_limit = MAX_HD;
u8 screen_fine[SCREEN_H];              /* 0: von dieser Zeile stehen nur SCREEN_W Punkte in screen, 1: alle S * S * SCREEN_W */
u16 screen[SCREEN_H * MAX_HD * SCREEN_W * MAX_HD];
static _Thread_local u16 bg[4][MAXW], obj[MAXW];
static u16 flat[4][SCREEN_W];
static _Thread_local u8 obj_at[MAXW], obj_win[MAXW], win[MAXW];      /* obj_at: Rang, 4 = halbdurchsichtig, 8 = vorhanden */

static u8 blank[4];                     /* in flat steht nur Durchsichtiges */
static _Thread_local int obj_from, obj_to, obj_ranks, obj_semi;      /* was obj_line hinterlaesst: Spalten, Raenge (Bits), Halbdurchsichtiges */

static u16 color(int i) { return ((u16 *)m.pal)[i] & 0x7FFF; }
static void text_line(int n, int y, u16 *o) {
    u32 ctl = IO(8 + 2 * n), size = ctl >> 14, chars = (ctl >> 2 & 3) << 14, map = (ctl >> 8 & 31) << 11, deep = ctl >> 7 & 1, sx = IO(0x10 + 4 * n) & 511;
    if (ctl & 64) y -= y % ((IO(0x4C) >> 4 & 15) + 1);
    u32 Y = (y + IO(0x12 + 4 * n)) & (size & 2 ? 511 : 255);
    u32 row = map + (Y >> 3 & 31) * 64 + (Y >> 8 ? size == 3 ? 0x1000 : 0x800 : 0);
    int some = 0;
    for (int x = -(int)(sx & 7); x < SCREEN_W; x += 8) {
        u32 X = (x + sx) & (size & 1 ? 511 : 255), e = *(u16 *)(m.vram + ((row + (X >> 3 & 31) * 2 + (X >> 8 ? 0x800 : 0)) & 0xFFFF));
        u32 line = e & 0x800 ? 7 - (Y & 7) : Y & 7, at = chars + (e & 1023) * (deep ? 64 : 32) + line * (deep ? 8 : 4);
        int f = e >> 10 & 1;
        if (at >= 0x10000) { for (int i = 0; i < 8; i++) if ((u32)(x + i) < SCREEN_W) o[x + i] = CLEAR; continue; }
        const u8 *p = m.vram + at;
        int whole = x >= 0 && x <= SCREEN_W - 8;
        u16 part[8], *q = whole ? o + x : part;
        u32 lo = *(u32 *)p, hi = deep ? *(u32 *)(p + 4) : 0;
        if (!(lo | hi)) for (int i = 0; i < 8; i++) q[i] = CLEAR;
        else {
            const u16 *pal = (u16 *)m.pal + (deep ? 0 : (e >> 12) * 16);
            int k = f ? 7 : 0, step = f ? -1 : 1;
            some = 1;
            if (deep) for (int i = 0; i < 8; i++, k += step) { u32 c = p[i]; q[k] = c ? pal[c] & 0x7FFF : CLEAR; }
            else for (int i = 0; i < 8; i++, k += step, lo >>= 4) { u32 c = lo & 15; q[k] = c ? pal[c] & 0x7FFF : CLEAR; }
        }
        if (!whole) for (int i = 0; i < 8; i++) if ((u32)(x + i) < SCREEN_W) o[x + i] = part[i];
    }
    blank[n] = !some;
    int mh = (IO(0x4C) & 15) + 1;
    if (ctl & 64 && mh > 1) for (int x = 0; x < SCREEN_W; x++) o[x] = o[x - x % mh];
}
/* dieselbe Zeile in feiner Aufloesung, Teilzeile k; ersetzt Kacheln, zu denen das Paket ein Bild hat */
static void pack_line(int n, int y, int k, int S, u16 *o) {
    u32 ctl = IO(8 + 2 * n), size = ctl >> 14, chars = (ctl >> 2 & 3) << 14, map = (ctl >> 8 & 31) << 11, deep = ctl >> 7 & 1, sx = IO(0x10 + 4 * n) & 511;
    if (ctl & 64 && IO(0x4C) & 255) return;                     /* Mosaik: so lassen */
    u32 Y = (y + IO(0x12 + 4 * n)) & (size & 2 ? 511 : 255), row = map + (Y >> 3 & 31) * 64 + (Y >> 8 ? size == 3 ? 0x1000 : 0x800 : 0);
    for (int x = -(int)(sx & 7); x < SCREEN_W; x += 8) {
        u32 X = (x + sx) & (size & 1 ? 511 : 255), e = *(u16 *)(m.vram + ((row + (X >> 3 & 31) * 2 + (X >> 8 ? 0x800 : 0)) & 0xFFFF));
        const Image *q = pack_tile(chars + (e & 1023) * (deep ? 64 : 32), deep, e >> 12);
        if (!q) continue;
        int v = (Y & 7) * S + k;
        const u16 *p = q->px + (size_t)(e & 0x800 ? 8 * S - 1 - v : v) * 8 * S;
        for (int i = 0; i < 8 * S; i++) if ((u32)(x * S + i) < (u32)(SCREEN_W * S)) o[x * S + i] = p[e & 0x400 ? 8 * S - 1 - i : i];
    }
}
static void affine_line(int n, int y, int sub, int S, u16 *o) {
    u32 ctl = IO(8 + 2 * n), mode = IO(0) & 7, wrap = ctl >> 13 & 1, base = 0x20 + 16 * (n - 2), page = IO(0) & 16 ? 0xA000 : 0;
    i32 pa = (i16)IO(base), pb = (i16)IO(base + 2), pc = (i16)IO(base + 4), pd = (i16)IO(base + 6), X = m.ref[n - 2][0], Y = m.ref[n - 2][1];
    int mh = ctl & 64 ? (IO(0x4C) & 15) + 1 : 1, mv = ctl & 64 ? (IO(0x4C) >> 4 & 15) + 1 : 1;
    if (mv > 1) { X -= y % mv * pb; Y -= y % mv * pd; sub = 0; }
    X += pb * sub / S; Y += pd * sub / S;
    int w = mode == 5 ? 160 : mode > 2 ? 240 : 128 << (ctl >> 14), h = mode == 5 ? 128 : mode > 2 ? 160 : w;
    const u8 *map = m.vram + ((ctl >> 8 & 31) << 11), *chars = m.vram + ((ctl >> 2 & 3) << 14);
    if (S == 1 && mh == 1 && mode <= 2 && !pack_on) {           /* der haeufigste Fall */
        u32 at0 = map - m.vram, row = ctl >> 14, U = X, V = Y;
        const u16 *pal = (u16 *)m.pal;
        for (int x = 0; x < SCREEN_W; x++, U += pa, V += pc) {
            u32 u = (i32)U >> 8, v = (i32)V >> 8;
            if (wrap) { u &= w - 1; v &= w - 1; }
            else if ((u | v) >= (u32)w) { o[x] = CLEAR; continue; }
            u32 at = at0 + (v >> 3 << (4 + row)) + (u >> 3), c = at < 0x10000 ? chars[m.vram[at] * 64 + (v & 7) * 8 + (u & 7)] : 0;
            o[x] = c ? pal[c] & 0x7FFF : CLEAR;
        }
        return;
    }
    for (int x = 0; x < SCREEN_W * S; x++) {
        int sx = mh > 1 ? (x / S - x / S % mh) * S : x;
        i32 u = (X + (S == 1 ? pa * sx : pa * sx / S)) >> 8, v = (Y + (S == 1 ? pc * sx : pc * sx / S)) >> 8;
        if (mode <= 2) {
            if (wrap) { u &= w - 1; v &= w - 1; }
            else if ((u32)u >= (u32)w || (u32)v >= (u32)w) { o[x] = CLEAR; continue; }
            u32 at = map - m.vram + (v >> 3) * (w >> 3) + (u >> 3);
            const Image *q = pack_on && at < 0x10000 ? pack_tile(chars - m.vram + m.vram[at] * 64, 1, 0) : 0;
            if (q && S == pack_scale) {
                u32 fu = (X + pa * sx / S) & 0x7FF, fv = (Y + pc * sx / S) & 0x7FF;
                o[x] = q->px[(fv * S >> 8) * 8 * S + (fu * S >> 8)];
                continue;
            }
            u32 c = at < 0x10000 ? chars[m.vram[at] * 64 + (v & 7) * 8 + (u & 7)] : 0;
            o[x] = c ? color(c) : CLEAR;
        } else if ((u32)u >= (u32)w || (u32)v >= (u32)h) o[x] = CLEAR;
        else if (mode == 4) { u32 c = m.vram[page + v * 240 + u]; o[x] = c ? color(c) : CLEAR; }
        else o[x] = ((u16 *)(m.vram + (mode == 5 ? page : 0)))[v * w + u] & 0x7FFF;
    }
}
static const u8 obj_w[4][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}, {8, 8, 8, 8}}, obj_h[4][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}, {8, 8, 8, 8}};
/* Welche Figuren liegen auf dieser Zeile; liefert, ob eine davon gedreht ist */
static u8 found[128];
static int n_found, turn_from, turn_to;       /* Spalten mit gedrehten Figuren */
static int obj_find(int y) {
    int turned = 0;
    n_found = 0; turn_from = SCREEN_W; turn_to = 0;
    if (!(IO(0) & 0x1000)) return 0;
    for (int i = 0; i < 128; i++) {
        const u16 *a = (u16 *)(m.oam + 8 * i);
        int aff = a[0] >> 8 & 1, twice = a[0] >> 9 & 1;
        if (!aff && twice) continue;
        int h = obj_h[a[0] >> 14][a[1] >> 14] << (aff && twice);
        if (((y - (a[0] & 255)) & 255) >= h || (a[0] >> 10 & 3) == 3) continue;
        found[n_found++] = i;
        turned |= aff;
        if (aff) {
            int x = (i32)((u32)a[1] << 23) >> 23, e = x + (obj_w[a[0] >> 14][a[1] >> 14] << twice);
            if (x < turn_from) turn_from = x < 0 ? 0 : x;
            if (e > turn_to) turn_to = e > SCREEN_W ? SCREEN_W : e;
        }
    }
    return turned;
}
/* eine ungedrehte Figur ohne Mosaik in Originalgroesse, kachelweise */
static void obj_plain(const u16 *a, int w, int h, int row, int one, int from, int to) {
    int x0 = (i32)((u32)a[1] << 23) >> 23, deep = a[0] >> 13 & 1, kind = a[0] >> 10 & 3, prio = a[2] >> 10 & 3, flip = a[1] >> 12 & 1, tile = a[2] & 1023;
    int v = a[1] >> 13 & 1 ? h - 1 - row : row, t = one ? tile + (v >> 3) * (w >> 3 << deep) : (deep ? tile & ~1 : tile) + (v >> 3) * 32;
    const u16 *pal = (u16 *)m.pal + 256 + (deep ? 0 : (a[2] >> 12) * 16);
    u8 mark = 8 | prio | (kind == 1) << 2;
    for (int n = 0; n < w >> 3; n++) {
        int x = x0 + n * 8;
        if (x + 8 <= from || x >= to) continue;
        const u8 *p = m.vram + 0x10000 + (((t + ((flip ? (w >> 3) - 1 - n : n) << deep)) & 1023) << 5) + (v & 7) * (deep ? 8 : 4);
        u32 bits = *(u32 *)p;
        int whole = x >= from && x + 8 <= to;
        if (whole && !bits && (!deep || !*(u32 *)(p + 4))) {           /* leer: zaehlt nur, wo schon eine Figur steht */
            u32 there[2];
            memcpy(there, obj_at + x, 8);
            if (kind == 2 || !(there[0] | there[1])) continue;
        }
        for (int i = 0; i < 8; i++, bits >>= 4) {
            int X = x + (flip ? 7 - i : i);
            u32 c = deep ? p[i] : bits & 15;
            if (!whole && (X < from || X >= to)) continue;
            if (kind == 2) { if (c) obj_win[X] = 1; continue; }
            u32 was = obj_at[X];
            if (was && prio >= (int)(was & 3)) continue;
            if (c) { obj[X] = pal[c] & 0x7FFF; obj_at[X] = mark; }
            else if (was) obj_at[X] = (was & ~3) | prio;
        }
    }
}
static void obj_line(int y, int sub, int S, int x0_, int x1_) {      /* nur die Spalten von x0_ bis x1_ */
    int W = SCREEN_W * S, mode = IO(0) & 7, one = IO(0) >> 6 & 1;
    obj_from = W; obj_to = 0; obj_ranks = obj_semi = 0;
    if (IO(0) & 0x8000) memset(obj_win, 0, W);
    if (!n_found) return;
    memset(obj_at, 0, W);
    for (int j = 0; j < n_found; j++) {
        const u16 *a = (u16 *)(m.oam + 8 * found[j]);
        int aff = a[0] >> 8 & 1, twice = aff && a[0] >> 9 & 1, kind = a[0] >> 10 & 3, deep = a[0] >> 13 & 1, mos = a[0] >> 12 & 1;
        int w = obj_w[a[0] >> 14][a[1] >> 14], h = obj_h[a[0] >> 14][a[1] >> 14], bw = w << twice, bh = h << twice;
        int x0 = (i32)((u32)a[1] << 23) >> 23, tile = a[2] & 1023, prio = a[2] >> 10 & 3, pal = a[2] >> 12;
        int mh = mos ? (IO(0x4C) >> 8 & 15) + 1 : 1, mv = mos ? (IO(0x4C) >> 12) + 1 : 1;
        int row = (y - (a[0] & 255)) & 255, k = sub;
        if (mv > 1) { row -= y % mv; if (row < 0) row = 0; k = 0; }
        i32 pa = 256, pb = 0, pc = 0, pd = 256;
        if (aff) { const u16 *p = (u16 *)(m.oam + (a[1] >> 9 & 31) * 32); pa = (i16)p[3]; pb = (i16)p[7]; pc = (i16)p[11]; pd = (i16)p[15]; }
        if (mode >= 3 && tile < 512) continue;
        int from = x0 < 0 ? 0 : x0 * S, to = (x0 + bw) * S;
        const Image *q = pack_on ? pack_object(found[j]) : 0;
        if (S != pack_scale || mos) q = 0;
        if (to > W) to = W;
        if (from < x0_ * S) from = x0_ * S;
        if (to > x1_ * S) to = x1_ * S;
        if (from >= to) continue;
        if (kind != 2) {
            if (from < obj_from) obj_from = from;
            if (to > obj_to) obj_to = to;
            obj_ranks |= 1 << prio; obj_semi |= kind == 1;
        }
        if (S == 1 && !aff && !mos && !q) { obj_plain(a, w, h, row, one, from, to); continue; }
        for (int x = from; x < to; x++) {
            int dx = x - x0 * S, u, v, fu = 0, fv = 0;
            if (mh > 1) { dx = (x / S - x / S % mh - x0) * S; if (dx < 0) dx = 0; }
            if (aff) {
                i32 cx = dx - bw * S / 2, cy = (row - bh / 2) * S + k;
                u = ((pa * cx + pb * cy) / S + (w << 7)) >> 8; v = ((pc * cx + pd * cy) / S + (h << 7)) >> 8;
                if (S == 1) { u = (pa * cx + pb * cy + (w << 7)) >> 8; v = (pc * cx + pd * cy + (h << 7)) >> 8; }
                if ((u32)u >= (u32)w || (u32)v >= (u32)h) continue;
                if (q) { fu = ((pa * cx + pb * cy) / S + (w << 7)) * S >> 8; fv = ((pc * cx + pd * cy) / S + (h << 7)) * S >> 8; }
            } else {
                u = dx / S; v = row;
                fu = dx; fv = v * S + k;
                if (a[1] >> 12 & 1) u = w - 1 - u, fu = w * S - 1 - fu;
                if (a[1] >> 13 & 1) v = h - 1 - v, fv = h * S - 1 - fv;
            }
            int t = one ? tile + (v >> 3) * (w >> 3 << deep) : (deep ? tile & ~1 : tile) + (v >> 3) * 32;
            u32 at = 0x10000 + (((t + (u >> 3 << deep)) & 1023) << 5) + (deep ? (v & 7) * 8 + (u & 7) : (v & 7) * 4 + ((u & 7) >> 1));
            u32 c = deep ? m.vram[at] : m.vram[at] >> (u & 1) * 4 & 15, dot = q ? q->px[(size_t)fv * w * S + fu] : 0;
            if (q) c = !(dot & CLEAR);
            if (kind == 2) { if (c) obj_win[x] = 1; continue; }
            if (obj_at[x] && prio >= (obj_at[x] & 3)) continue;
            if (c) { obj[x] = q ? dot : color(256 + (deep ? c : pal * 16 + c)); obj_at[x] = 8 | prio | (kind == 1) << 2; }
            else if (obj_at[x]) obj_at[x] = (obj_at[x] & ~3) | prio;       /* wie das Original: auch leere Punkte aendern den Rang */
        }
    }
}
static void windows(int y, int S) {
    u32 d = IO(0);
    int W = SCREEN_W * S;
    if (!(d & 0xE000)) return;                  /* compose sieht dann nicht hin */
    memset(win, IO(0x4A) & 63, W);
    if (d & 0x8000 && d & 0x1000) for (int x = 0; x < W; x++) if (obj_win[x]) win[x] = IO(0x4A) >> 8 & 63;
    for (int n = 1; n >= 0; n--) {
        if (!(d >> (13 + n) & 1)) continue;
        int y1 = IO(0x44 + 2 * n) >> 8, y2 = IO(0x44 + 2 * n) & 255, x1 = IO(0x40 + 2 * n) >> 8, x2 = IO(0x40 + 2 * n) & 255, v = IO(0x48) >> 8 * n & 63;
        if (y1 <= y2 ? y < y1 || y >= y2 : y < y1 && y >= y2) continue;
        if (x1 > SCREEN_W) x1 = SCREEN_W;
        if (x1 <= x2) { if (x2 > SCREEN_W) x2 = SCREEN_W; if (x2 > x1) memset(win + x1 * S, v, (x2 - x1) * S); }
        else { memset(win + x1 * S, v, (SCREEN_W - x1) * S); memset(win, v, x2 * S); }
    }
}
static u16 mix(u32 a, u32 b, u32 ea, u32 eb) {
    u32 r = ((a & 31) * ea + (b & 31) * eb) >> 4, g = ((a >> 5 & 31) * ea + (b >> 5 & 31) * eb) >> 4, l = ((a >> 10 & 31) * ea + (b >> 10 & 31) * eb) >> 4;
    return (r > 31 ? 31 : r) | (g > 31 ? 31 : g) << 5 | (l > 31 ? 31 : l) << 10;
}
/* Von hinten nach vorn: jede Ebene legt sich ueber das Bisherige. Wo gemischt wird, bleibt auch das Zweitoberste stehen. Oben steht, wem ein Punkt gehoert */
static void compose(u16 *out, int from, int W, const u16 *const layer[4], u32 shown) {
    static _Thread_local u32 top[MAXW], under[MAXW];
    u32 ctl = IO(0x50), first = ctl & 63, second = ctl >> 8 & 63, fx = ctl >> 6 & 3, ea = IO(0x52) & 31, eb = IO(0x52) >> 8 & 31, ey = IO(0x54) & 31;
    if (ea > 16) ea = 16;
    if (eb > 16) eb = 16;
    if (ey > 16) ey = 16;
    int framed = IO(0) & 0xE000, objects = n_found && obj_to > obj_from, semi = objects && obj_semi, plain = !semi && (!fx || !first || (fx > 1 && !ey));
    int a = objects && obj_from > from ? obj_from : from, b = objects && obj_to < W ? obj_to : W;
    u16 back = color(0);
    if (plain) for (int x = from; x < W; x++) out[x] = back;
    else for (int x = from; x < W; x++) top[x] = under[x] = back | 5 << 16;
    for (int p = 3; p >= 0; p--) {
        for (int i = 3; i >= 0; i--) {
            if (!(shown >> i & 1) || (IO(8 + 2 * i) & 3) != p || blank[i]) continue;
            const u16 *l = layer[i];
            if (plain && !framed) { for (int x = from; x < W; x++) { u32 v = l[x]; if (!(v & CLEAR)) out[x] = v; } }
            else if (plain) { for (int x = from; x < W; x++) { u32 v = l[x]; if (!(v & CLEAR) && win[x] >> i & 1) out[x] = v; } }
            else for (int x = from; x < W; x++) { u32 v = l[x]; if (!(v & CLEAR) && (!framed || win[x] >> i & 1)) { under[x] = top[x]; top[x] = v | i << 16; } }
        }
        if (!objects || !(obj_ranks >> p & 1)) continue;
        for (int x = a; x < b; x++) {
            u32 is = obj_at[x];
            if ((is & 11) != (8u | p) || (framed && !(win[x] & 16))) continue;
            if (plain) out[x] = obj[x]; else { under[x] = top[x]; top[x] = obj[x] | 4 << 16 | (is & 4) << 24; }
        }
    }
    if (plain) return;
    for (int x = from; x < W; x++) {
        u32 r = top[x], who = r >> 16 & 7, u = under[x];
        if (r >> 26 && second >> (u >> 16 & 7) & 1) r = mix(r, u, ea, eb);
        else if (fx && first >> who & 1 && (!framed || win[x] & 32)) {
            if (fx == 1) { if (second >> (u >> 16 & 7) & 1) r = mix(r, u, ea, eb); }
            else r = mix(r, fx == 2 ? 0x7FFF : 0, 16 - ey, ey);
        }
        out[x] = r & 0x7FFF;
    }
}
static int line_hd = 1;         /* gilt fuer ein ganzes Bild */
static struct { int y, S, s, W; u32 shown, turned; u16 *out; atomic_int next; } job;
static void sub_lines(void) {               /* die feinen Teilzeilen einer Zeile */
    int y = job.y, S = job.S, s = job.s, W = job.W;
    const u16 *layer[4];
    for (int n = 0; n < 4; n++) {
        layer[n] = bg[n];
        if (!((job.shown & ~job.turned) >> n & 1)) continue;
        if (s == 1) layer[n] = flat[n]; else for (int x = 0; x < SCREEN_W; x++) for (int i = 0; i < s; i++) bg[n][x * s + i] = flat[n][x];
    }
    for (int k; (k = atomic_fetch_add(&job.next, 1)) < s;) {
        for (int n = 2; n < 4; n++) if (job.turned >> n & 1) affine_line(n, y, k, s, bg[n]);
        if (pack_on) for (int n = 0; n < 4; n++) if ((job.shown & ~job.turned) >> n & 1) {
            if (pack_scale) for (int x = 0; x < W; x++) bg[n][x] = flat[n][x / s];
            pack_line(n, y, k, s, s == 1 && !pack_scale ? flat[n] : bg[n]);
            if (pack_scale) layer[n] = bg[n];
        }
        obj_line(y, k, s, 0, SCREEN_W);
        windows(y, s);
        compose(job.out + (size_t)k * SCREEN_W * S, 0, SCREEN_W * s, layer, job.shown);
    }
}
static void turned_objects(void) {          /* die Spalten, in denen gedrehte Figuren stehen; alle Ebenen liegen grob in flat */
    int S = job.S;
    const u16 *layer[4];
    for (int n = 0; n < 4; n++) {
        layer[n] = bg[n];
        if (job.shown >> n & 1) for (int x = turn_from; x < turn_to; x++) for (int i = 0; i < S; i++) bg[n][x * S + i] = flat[n][x];
    }
    for (int k; (k = atomic_fetch_add(&job.next, 1)) < S;) {
        obj_line(job.y, k, S, turn_from, turn_to);
        windows(job.y, S);
        compose(job.out + (size_t)k * job.W, turn_from * S, turn_to * S, layer, job.shown);
    }
}
void ppu_line(int y) {
    if (!y) line_hd = pack_scale ? pack_scale : hd < hd_limit ? hd : hd_limit;
    int S = line_hd, W = SCREEN_W * S;
    u16 *out = screen + (size_t)y * S * W;
    u32 d = IO(0), mode = d & 7;
    static const u8 has[8] = {15, 7, 12, 4, 4, 4, 0, 0}, turns[8] = {0, 4, 12, 4, 4, 4, 0, 0};
    u32 shown = d >> 8 & 15 & has[mode], turned = shown & turns[mode];
    if (no_picture) ;
    else if (d & 0x80) { for (int i = 0; i < SCREEN_W; i++) out[i] = 0x7FFF; screen_fine[y] = 0; }
    else {
        int objects = obj_find(y), fine = pack_scale;                           /* lohnt sich die feine Aufloesung in dieser Zeile? */
        for (int n = 2; n < 4; n++) if (turned >> n & 1) {
            int b = 0x20 + 16 * (n - 2);
            if (IO(b) != 256 || IO(b + 2) || IO(b + 4) || (IO(b + 6) != 256 && mode > 2) || m.ref[n - 2][0] & 255 || m.ref[n - 2][1] & 255) fine = 1;
        }
        if (S == 1) fine = objects = 0;
        for (int n = 0; n < 4; n++) { blank[n] = 0; if ((shown & ~turned) >> n & 1) text_line(n, y, flat[n]); }
        if (pack_on) memset(blank, 0, sizeof blank);        /* das Paket malt noch hinein */
        job.y = y; job.S = S; job.s = fine ? S : 1; job.W = W; job.shown = shown; job.turned = turned; job.out = out; job.next = 0;
        if (fine && !pack_on && S > 2) everybody(sub_lines); else sub_lines();
        screen_fine[y] = fine || (objects && turn_from < turn_to);
        if (!fine && screen_fine[y]) {                                          /* nur gedrehte Figuren: ringsum genuegt die grobe Zeile */
            for (int x = SCREEN_W - 1; x >= 0; x--) for (int i = S - 1; i >= 0; i--) out[x * S + i] = out[x];
            for (int k = 1; k < S; k++) memcpy(out + (size_t)k * W, out, W * 2);
            for (int n = 2; n < 4; n++) if (turned >> n & 1) memcpy(flat[n], bg[n], sizeof flat[n]);
            job.next = 0;
            if ((turn_to - turn_from) * S * S > 4000) everybody(turned_objects); else turned_objects();
        }
    }
    for (int n = 0; n < 2; n++) if (mode && mode < 6) { m.ref[n][0] += (i16)IO(0x22 + 16 * n); m.ref[n][1] += (i16)IO(0x26 + 16 * n); }
}
void ppu_frame(void) {
    screen_hd = line_hd;
    for (int n = 0; n < 2; n++) for (int k = 0; k < 2; k++) {
        int b = 0x28 + 16 * n + 4 * k;
        m.ref[n][k] = (i32)((IO(b) | (u32)IO(b + 2) << 16) << 4) >> 4;
    }
}

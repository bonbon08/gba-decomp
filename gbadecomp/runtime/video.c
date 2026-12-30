/* Bildausgabe: Farben, Kanten und Farbverlaeufe glaetten, Raster */
#include <stdlib.h>
#include "video.h"
int no_picture;
int smooth, lcd, raster, blend;
static u32 lut[32768];
static int lut_kind = -1;
static void colors(void) {
    if (lut_kind == lcd) return;
    lut_kind = lcd;
    for (u32 i = 0; i < 32768; i++) {
        u32 r = i & 31, g = i >> 5 & 31, b = i >> 10 & 31;
        if (lcd) {                      /* blasser Bildschirm des Originals */
            u32 R = r * 26 + g * 4 + b * 2, G = g * 24 + b * 8, B = r * 6 + g * 4 + b * 22;
            R = (R > 960 ? 960 : R) >> 2; G = (G > 960 ? 960 : G) >> 2; B = (B > 960 ? 960 : B) >> 2;
            lut[i] = R << 16 | G << 8 | B;
        } else lut[i] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
    }
}
/* Scale2x auf Nummern: rundet Treppen, ohne neue Farben zu erfinden */
static void twice(const u8 *in, int n, u8 *out) {
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        const u8 *p = in + y * n + x;
        u8 e = *p, b = y ? p[-n] : e, g = y < n - 1 ? p[n] : e, d = x ? p[-1] : e, f = x < n - 1 ? p[1] : e, *o = out + (y * 2 * n + x) * 2;
        int on = b != g && d != f;
        o[0] = on && d == b ? d : e; o[1] = on && b == f ? f : e;
        o[n * 2] = on && d == g ? d : e; o[n * 2 + 1] = on && g == f ? f : e;
    }
}
/* Ein Bildpunkt samt Umgebung (5 x 5) in 32-facher Feinheit. Gerechnet wird nur mit dem Muster, nicht mit den Farben: so hilft der
   Zwischenspeicher auch, wenn sich beim Ueberblenden alle Farben aendern. Je Ausgabepunkt bis zu vier Anteile (Nummer, Zahl der Proben) */
enum { FINE = 32, CACHE = 1 << 14 };
typedef struct { u8 who[4], n[4]; } Mix;
static struct { u8 key[25], used; } *keys;
static Mix *blocks;
static void soften(const u8 *near, Mix *out, int S) {
    static u8 a[40 * 40], b[80 * 80];
    int n = 5;
    memcpy(a, near, 25);
    for (int c = 1; c < FINE; c *= 2) {
        twice(a, n, b);
        int w = n * 2, keep = c * 2 + 4;        /* Mitte und zwei Punkte Rand behalten */
        for (int y = 0; y < keep; y++) memcpy(a + y * keep, b + (y + (w - keep) / 2) * w + (w - keep) / 2, keep);
        n = keep;
    }
    for (int oy = 0; oy < S; oy++) for (int ox = 0; ox < S; ox++) {
        Mix *o = &out[oy * S + ox];
        int k = 0;
        memset(o, 0, sizeof *o);
        for (int i = 0; i < smooth; i++) {
            int rev = 0, j = 0;
            for (int q = 1, r = smooth / 2; r; q <<= 1, r >>= 1) if (i & q) rev += r;
            int x = (ox * 2 * smooth + 2 * i + 1) * FINE / (2 * smooth * S), y = (oy * 2 * smooth + 2 * rev + 1) * FINE / (2 * smooth * S);
            u8 c = a[(y + 2) * n + x + 2];
            while (j < k && o->who[j] != c) j++;
            if (j == k) { if (k < 4) o->who[k++] = c; else j = 3; }
            o->n[j]++;
        }
    }
}
static int even(const u16 *p, int S, int W) {
    for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) if (p[y * W + x] != *p) return 0;
    return 1;
}
static u16 (*tiny)[SCREEN_W];           /* das Bild in seiner eigenen Aufloesung */
static void edges(u32 *buf, int S, int W) {
    static int was_s, was_n;
    if (was_s != S || was_n != smooth) {
        was_s = S; was_n = smooth;
        free(keys); free(blocks);
        keys = calloc(CACHE, sizeof *keys); blocks = malloc((size_t)CACHE * S * S * sizeof *blocks);
    }
    for (int y = 0; y < SCREEN_H; y++) {
        const u16 *r[5];
        for (int k = 0; k < 5; k++) { int t = y + k - 2; r[k] = tiny[t < 0 ? 0 : t >= SCREEN_H ? SCREEN_H - 1 : t]; }
        for (int x = 0; x < SCREEN_W; x++) {
            int l = x ? x - 1 : 0, q = x < SCREEN_W - 1 ? x + 1 : x;
            u16 e = r[2][x];
            if (r[1][l] == e && r[1][x] == e && r[1][q] == e && r[2][l] == e && r[2][q] == e && r[3][l] == e && r[3][x] == e && r[3][q] == e) continue;
            if (!even(screen + ((size_t)y * W + x) * S, S, W)) continue;        /* fein gezeichnete Stellen bleiben, wie sie sind */
            u16 col[25];
            u8 near[25];
            int n = 0;
            u64 h = 0;
            for (int j = 0, k = 0; j < 5; j++) for (int i = -2; i <= 2; i++, k++) {
                int t = x + i, w = 0;
                u16 c = r[j][t < 0 ? 0 : t >= SCREEN_W ? SCREEN_W - 1 : t];
                while (w < n && col[w] != c) w++;
                if (w == n) col[n++] = c;
                near[k] = w;
                h = (h ^ w) * 0x9E3779B97F4A7C15ull;
            }
            u32 at = h >> 40 & (CACHE - 1);
            Mix *b = blocks + (size_t)at * S * S;
            if (!keys[at].used || memcmp(keys[at].key, near, 25)) { soften(near, b, S); memcpy(keys[at].key, near, 25); keys[at].used = 1; }
            for (int j = 0; j < S; j++) for (int i = 0; i < S; i++, b++) {
                u32 *o = buf + ((size_t)y * S + j) * W + x * S + i;
                if (!b->n[1]) { *o = lut[col[b->who[0]] & 0x7FFF]; continue; }
                u32 rb = 0, g = 0;
                for (int k = 0; k < 4 && b->n[k]; k++) { u32 c = lut[col[b->who[k]] & 0x7FFF]; rb += (c & 0xFF00FF) * b->n[k]; g += (c >> 8 & 255) * b->n[k]; }
                *o = (rb >> 16) / smooth << 16 | (rb & 0xFFFF) / smooth | g / smooth << 8;
            }
        }
    }
}
static int near_color(u16 a, u16 b) {   /* benachbarte Stufen eines Verlaufs */
    for (int s = 0; s < 15; s += 5) { int d = (a >> s & 31) - (b >> s & 31); if (d > 3 || d < -3) return 0; }
    return a != b;
}
static u32 between(u32 a, u32 b, int t) {       /* t: 0 bis 256 */
    return (((a & 0xFF00FF) * (256 - t) + (b & 0xFF00FF) * t) >> 8 & 0xFF00FF) | (((a & 0xFF00) * (256 - t) + (b & 0xFF00) * t) >> 8 & 0xFF00);
}
/* Himmel und Hintergruende aus schmalen waagrechten Streifen werden zum stufenlosen Verlauf */
static void gradients(u32 *buf, int S, int W) {
    enum { THIN = 12 };
    static u8 calm[SCREEN_H][SCREEN_W];         /* links und rechts davon dieselbe Farbe */
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) calm[y][x] = (x < 2 || (tiny[y][x - 1] == tiny[y][x] && tiny[y][x - 2] == tiny[y][x])) && (x > SCREEN_W - 3 || (tiny[y][x + 1] == tiny[y][x] && tiny[y][x + 2] == tiny[y][x]));
    for (int x = 0; x < SCREEN_W; x++) for (int y = 0, end; y < SCREEN_H; y = end) {
        for (end = y + 1; end < SCREEN_H && tiny[end][x] == tiny[y][x]; end++) {}
        if (end == SCREEN_H || !near_color(tiny[y][x], tiny[end][x])) continue;
        int next = end + 1;
        while (next < SCREEN_H && tiny[next][x] == tiny[end][x]) next++;
        int thin = end - y < next - end ? end - y : next - end, zone = thin * S;       /* je zur Haelfte beiderseits der Kante */
        if (thin > THIN) continue;
        u32 a = lut[tiny[y][x] & 0x7FFF], b = lut[tiny[end][x] & 0x7FFF];
        for (int s = 0; s < zone; s++) {
            int Y = end * S - zone / 2 + s;
            if (!calm[Y / S][x]) continue;
            u32 c = between(a, b, (2 * s + 1) * 128 / zone), *o = buf + (size_t)Y * W + x * S;
            for (int i = 0; i < S; i++) o[i] = c;
        }
    }
}
void video_image(u32 **out, int *w, int *h) {
    static u32 buf[SCREEN_H * MAX_HD * SCREEN_W * MAX_HD];
    static u16 small[SCREEN_H][SCREEN_W];
    int S = screen_hd, W = SCREEN_W * S, H = SCREEN_H * S;
    tiny = small;
    colors();
    for (int i = 0; i < W * H; i++) buf[i] = lut[screen[i] & 0x7FFF];
    if (S > 1 && (smooth || blend)) {
        for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) small[y][x] = screen[((size_t)y * S + S / 2) * W + x * S + S / 2];
        if (smooth) edges(buf, S, W);
        if (blend) gradients(buf, S, W);
    }
    if (raster && S > 1) for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (y % S == S - 1 || x % S == S - 1) {
        u32 *c = &buf[(size_t)y * W + x];
        *c = (*c >> 1 & 0x7F7F7F) + (*c >> 2 & 0x3F3F3F);
    }
    *out = buf; *w = W; *h = H;
}

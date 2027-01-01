/* Bildausgabe: Farben, Kanten und Farbverlaeufe glaetten, Raster */
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <unistd.h>
#include "video.h"
int no_picture;
int smooth, lcd, raster, blend, red_low, video_corners;
static u32 lut[32768];
static int lut_kind = -1;
static void colors(void) {
    if (lut_kind == (lcd | red_low << 1)) return;
    lut_kind = lcd | red_low << 1;
    for (u32 i = 0; i < 32768; i++) {
        u32 r = i & 31, g = i >> 5 & 31, b = i >> 10 & 31;
        if (lcd) {                      /* blasser Bildschirm des Originals */
            u32 R = r * 26 + g * 4 + b * 2, G = g * 24 + b * 8, B = r * 6 + g * 4 + b * 22;
            R = (R > 960 ? 960 : R) >> 2; G = (G > 960 ? 960 : G) >> 2; B = (B > 960 ? 960 : B) >> 2;
            lut[i] = R << 16 | G << 8 | B;
        } else lut[i] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
        if (red_low) lut[i] = 0xFF000000 | (lut[i] & 0xFF00) | lut[i] >> 16 | (lut[i] & 255) << 16;
    }
}
/* Scale2x auf Nummern: rundet Treppen, ohne neue Farben zu erfinden. Ein Punkt Rand ringsum gehoert zu `in`, die Zeilen sind ROW lang */
enum { ROW = 48 };
static inline void twice(const u8 *in, int n, u8 *out) {
    for (int y = 0; y < n; y++, in += ROW, out += 2 * ROW) for (int x = 0; x < n; x++) {
        u8 e = in[x], b = in[x - ROW], g = in[x + ROW], d = in[x - 1], f = in[x + 1], on = -((b != g) & (d != f));
        u8 db = -(d == b) & on, bf = -(b == f) & on, dg = -(d == g) & on, gf = -(g == f) & on;
        out[2 * x] = (d & db) | (e & ~db); out[2 * x + 1] = (f & bf) | (e & ~bf);
        out[ROW + 2 * x] = (d & dg) | (e & ~dg); out[ROW + 2 * x + 1] = (f & gf) | (e & ~gf);
    }
}
/* Ein Bildpunkt samt Umgebung (5 x 5) in 32-facher Feinheit. Gerechnet wird nur mit dem Muster, nicht mit den Farben: so hilft der
   Zwischenspeicher auch, wenn sich beim Ueberblenden alle Farben aendern. Je beteiligter Farbe steht da, wie viele von `smooth` Proben sie trifft */
enum { FINE = 32, SLOTS_N = 1 << 17, ARENA = 20 << 20 };
typedef struct { u8 key[25], n, who[25], share[]; } Block;       /* share: n mal S * S Anteile */
/* zwei Generationen: ist die junge voll, wird sie zur alten; was noch gebraucht wird, wandert von dort herueber */
static _Atomic(Block *) *table, *table_old;
static u8 *arena, *arena_old;
static atomic_size_t used;
static atomic_int entries_n;
static int block_s, block_smooth;
static u16 probe[MAX_HD * MAX_HD * 16];         /* wo die Proben jedes Ausgabepunkts liegen */
static void probes(int S) {
    for (int oy = 0; oy < S; oy++) for (int ox = 0; ox < S; ox++) for (int i = 0; i < smooth; i++) {
        int rev = 0;
        for (int q = 1, r = smooth / 2; r; q <<= 1, r >>= 1) if (i & q) rev += r;
        int x = (ox * 2 * smooth + 2 * i + 1) * FINE / (2 * smooth * S), y = (oy * 2 * smooth + 2 * rev + 1) * FINE / (2 * smooth * S);
        probe[(oy * S + ox) * smooth + i] = (y + 2) * ROW + x + 2;
    }
}
static int soften(const u8 *near, u8 *who, u8 *share, int S) {   /* liefert die Zahl der Farben */
    u8 room[2][ROW * ROW], place[25];
    int colors = 0, cur = 0;
    /* Mitte bei (3, 3): zwei Punkte Rand werden verdoppelt, einer mehr wird dafuer gelesen */
    memset(room[0], 0, 8 * ROW);
    for (int y = 0; y < 7; y++) for (int x = 0; x < 7; x++) { int v = y - 1, u = x - 1; v = v < 0 ? 0 : v > 4 ? 4 : v; u = u < 0 ? 0 : u > 4 ? 4 : u; room[0][y * ROW + x] = near[v * 5 + u]; }
    const u8 *in = room[0] + ROW + 1;           /* linke obere Ecke von Mitte samt zwei Punkten Rand */
    for (int c = 1; c < FINE; c *= 2) {
        cur ^= 1;
        twice(in, c + 4, room[cur]);            /* ergibt 2c Punkte Mitte mit vieren Rand */
        in = room[cur] + 2 * ROW + 2;
    }
    const u16 *p = probe;
    memset(place, 255, sizeof place);
    for (int o = 0; o < S * S; o++) for (int i = 0; i < smooth; i++) {
        u8 c = in[*p++];
        if (place[c] == 255) { place[c] = colors; who[colors] = c; memset(share + colors * S * S, 0, S * S); colors++; }
        share[place[c] * S * S + o]++;
    }
    return colors;
}
static void blocks_ready(int S) {               /* vor jedem Bild, solange nur ein Kern rechnet */
    if (!table) { table = calloc(SLOTS_N, sizeof *table); table_old = calloc(SLOTS_N, sizeof *table); arena = malloc(ARENA); arena_old = malloc(ARENA); }
    int other = block_s != S || block_smooth != smooth;
    if (!other && used < ARENA - (6 << 20) && entries_n < SLOTS_N / 2) return;
    _Atomic(Block *) *t = table; u8 *a = arena;
    table = table_old; arena = arena_old; table_old = t; arena_old = a;
    memset((void *)table, 0, SLOTS_N * sizeof *table);
    used = 0; entries_n = 0;
    if (!other) return;
    memset((void *)table_old, 0, SLOTS_N * sizeof *table);
    block_s = S; block_smooth = smooth;
    probes(S);
}
static const Block *block_for(const u8 *near, u64 h, int S, Block *spare) {
    u32 at = h >> 40 & (SLOTS_N - 1), first = at;
    Block *b = 0;
    int tries = 0;
    for (; tries < 32; tries++, at = (at + 1) & (SLOTS_N - 1)) {
        if (!(b = atomic_load_explicit(&table[at], memory_order_acquire))) break;
        if (!memcmp(b->key, near, 25)) return b;
    }
    const Block *made = 0;
    for (u32 o = first, i = 0; i < 32 && (b = table_old[o]); i++, o = (o + 1) & (SLOTS_N - 1)) if (!memcmp(b->key, near, 25)) { made = b; break; }
    if (!made) {
        memcpy(spare->key, near, 25);
        spare->n = soften(near, spare->who, spare->share, S);
        made = spare;
    }
    if (tries == 32) return made;
    size_t size = (sizeof *b + (size_t)made->n * S * S + 15) & ~(size_t)15, pos = atomic_fetch_add(&used, size);
    if (pos + size > ARENA) return made;
    b = (Block *)(arena + pos);
    memcpy(b, made, sizeof *b + (size_t)made->n * S * S);
    Block *none = 0;                            /* war ein anderer Kern schneller, liegt es eben doppelt da */
    if (atomic_compare_exchange_strong(&table[at], &none, b)) atomic_fetch_add(&entries_n, 1);
    return b;
}
typedef u16 Lane __attribute__((vector_size(16)));
typedef u8 Bytes __attribute__((vector_size(8)));
static inline Lane widen(const u8 *p) { Bytes b; memcpy(&b, p, 8); return __builtin_convertvector(b, Lane); }
/* acht Bildpunkte auf einmal mischen: Summe aus Anteil mal Farbe, geteilt durch die Zahl der Proben */
static void paint(const Block *b, const u32 *col, u32 *out, int S, int W, int shift) {
    if (b->n == 1) { u32 c = col[b->who[0]]; for (int j = 0; j < S; j++, out += W) for (int i = 0; i < S; i++) out[i] = c; return; }
    for (int j = 0; j < S; j++, out += W) {
        Lane r = {0}, g = {0}, l = {0};
        u8 line[8] = {0};
        for (int k = 0; k < b->n; k++) {
            u32 c = col[b->who[k]];
            memcpy(line, b->share + (k * S + j) * S, S);
            Lane w = widen(line);
            r += w * (u16)(c >> 16 & 255); g += w * (u16)(c >> 8 & 255); l += w * (u16)(c & 255);
        }
        r >>= shift; g >>= shift; l >>= shift;
        for (int i = 0; i < S; i++) out[i] = (u32)r[i] << 16 | (u32)g[i] << 8 | l[i];
    }
}
static int even(const u16 *p, int S, int W) {
    for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) if (p[y * W + x] != *p) return 0;
    return 1;
}
static u16 (*tiny)[SCREEN_W];           /* das Bild in seiner eigenen Aufloesung */
/* Eine Zeile des GBA in S Zeilen Ausgabe */
static void draw_row(u32 *buf, int y, int S, int W) {
    const u16 *line = screen + (size_t)y * S * W;
    u32 *to = buf + (size_t)y * S * W;
    int fine = screen_fine[y];
    if (S == 1 && video_corners) {              /* 16: oben links, 32: oben rechts, 64: unten links, 128: unten rechts */
        const u16 *u = tiny[y ? y - 1 : 0], *c = tiny[y], *d = tiny[y < SCREEN_H - 1 ? y + 1 : y];
        for (int x = 0; x < SCREEN_W; x++) {
            u32 a = u[x], b = d[x], code = 0;
            if (a != b) {
                u32 l = c[x ? x - 1 : 0], r = c[x < SCREEN_W - 1 ? x + 1 : x];
                if (l != r) code = (l == a) << 28 | (r == a) << 29 | (l == b) << 30 | (u32)(r == b) << 31;
            }
            to[x] = (lut[c[x] & 0x7FFF] & 0xFFFFFF) | code;
        }
        return;
    }
    if (S == 1) { for (int x = 0; x < W; x++) to[x] = lut[line[x] & 0x7FFF]; return; }
    if (fine) for (int i = 0; i < W * S; i++) to[i] = lut[line[i] & 0x7FFF];
    if (!smooth) {
        if (fine) return;
        for (int x = 0; x < SCREEN_W; x++) { u32 c = lut[line[x] & 0x7FFF]; for (int i = 0; i < S; i++) to[x * S + i] = c; }
        for (int k = 1; k < S; k++) memcpy(to + (size_t)k * W, to, W * 4);
        return;
    }
    int shift = __builtin_ctz(smooth);
    union { Block b; u8 room[sizeof(Block) + 25 * MAX_HD * MAX_HD]; } spare;
    const u16 *r[5];
    for (int k = 0; k < 5; k++) { int t = y + k - 2; r[k] = tiny[t < 0 ? 0 : t >= SCREEN_H ? SCREEN_H - 1 : t]; }
    for (int x = 0; x < SCREEN_W; x++, to += S) {
        int l = x ? x - 1 : 0, q = x < SCREEN_W - 1 ? x + 1 : x;
        u16 e = r[2][x];
        if (r[1][x] == e && r[2][l] == e && r[2][q] == e && r[3][x] == e && r[1][l] == e && r[1][q] == e && r[3][l] == e && r[3][q] == e) {
            if (!fine) { u32 c = lut[e & 0x7FFF]; for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) to[(size_t)j * W + i] = c; }
            continue;
        }
        if (fine && !even(line + x * S, S, W)) continue;                        /* fein gezeichnete Stellen bleiben, wie sie sind */
        u16 seen[25];
        u32 col[25];
        u8 near[25];
        int n = 0;
        u64 h = 0;
        for (int j = 0, k = 0; j < 5; j++) for (int i = -2; i <= 2; i++, k++) {
            int t = x + i, w = 0;
            if (!(j & 3) && (i & 3) == 2) { near[k] = 0; continue; }           /* so weit wirken die Ecken nicht */
            u16 c = r[j][t < 0 ? 0 : t >= SCREEN_W ? SCREEN_W - 1 : t];
            while (w < n && seen[w] != c) w++;
            if (w == n) { col[n] = lut[c & 0x7FFF]; seen[n++] = c; }
            near[k] = w;
            h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        }
        paint(block_for(near, h, S, &spare.b), col, to, S, W, shift);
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
enum { THIN = 12 };
static u8 calm[SCREEN_H][SCREEN_W];             /* links und rechts davon dieselbe Farbe */
static void find_calm(int y) {
    const u16 *t = tiny[y];
    for (int x = 0; x < SCREEN_W; x++) calm[y][x] = (x < 2 || (t[x - 1] == t[x] && t[x - 2] == t[x])) && (x > SCREEN_W - 3 || (t[x + 1] == t[x] && t[x + 2] == t[x]));
}
static void gradients(u32 *buf, int S, int W, int x0, int x1, const u8 *redo) {
    for (int x = x0; x < x1; x++) for (int y = 0, end; y < SCREEN_H; y = end) {
        for (end = y + 1; end < SCREEN_H && tiny[end][x] == tiny[y][x]; end++) {}
        if (end == SCREEN_H || !near_color(tiny[y][x], tiny[end][x])) continue;
        int next = end + 1;
        while (next < SCREEN_H && tiny[next][x] == tiny[end][x]) next++;
        int thin = end - y < next - end ? end - y : next - end, zone = thin * S;       /* je zur Haelfte beiderseits der Kante */
        if (thin > THIN) continue;
        u32 a = lut[tiny[y][x] & 0x7FFF], b = lut[tiny[end][x] & 0x7FFF];
        for (int s = 0; s < zone; s++) {
            int Y = end * S - zone / 2 + s;
            if (!redo[Y / S] || !calm[Y / S][x]) continue;
            u32 c = between(a, b, (2 * s + 1) * 128 / zone), *o = buf + (size_t)Y * W + x * S;
            for (int i = 0; i < S; i++) o[i] = c;
        }
    }
}

/* --- Auf alle Kerne verteilt --------------------------------------------- */
static struct { u32 *buf; int S, W, step; u8 redo[SCREEN_H]; atomic_int next; } job;
static void share_work(void) {
    int i;
    if (job.step == 0) while ((i = atomic_fetch_add(&job.next, 1)) < SCREEN_H) {
        if (blend && job.S > 1) find_calm(i);
        if (!job.redo[i]) continue;
        draw_row(job.buf, i, job.S, job.W);
    } else if (job.step == 1) while ((i = atomic_fetch_add(&job.next, 1)) < SCREEN_W / 8) gradients(job.buf, job.S, job.W, i * 8, i * 8 + 8, job.redo);
    else while ((i = atomic_fetch_add(&job.next, 1)) < SCREEN_H) if (job.redo[i]) {
        for (int y = i * job.S; y < (i + 1) * job.S; y++) for (int x = 0; x < job.W; x++) if (y % job.S == job.S - 1 || x % job.S == job.S - 1) {
            u32 *c = &job.buf[(size_t)y * job.W + x];
            *c = (*c >> 1 & 0x7F7F7F) + (*c >> 2 & 0x3F3F3F);
        }
    }
}
static int helpers = -1;
static atomic_int round_no, busy;
static void (*work)(void);
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t go = PTHREAD_COND_INITIALIZER;
static inline void breathe(void) {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__("yield");
#endif
}
static void *helper(void *arg) {
    (void)arg;
    for (int seen = 0;;) {
        for (int i = 0; i < 2000 && round_no == seen; i++) breathe();         /* kurz wach bleiben, meist kommt gleich mehr */
        if (round_no == seen) {
            pthread_mutex_lock(&lock);
            while (round_no == seen) pthread_cond_wait(&go, &lock);
            pthread_mutex_unlock(&lock);
        }
        seen = round_no;
        work();
        atomic_fetch_sub(&busy, 1);
    }
    return 0;
}
/* Ruft f auf allen Kernen zugleich; f holt sich seine Stuecke selbst */
void everybody(void (*f)(void)) {
    if (helpers < 0) {
        int n = sysconf(_SC_NPROCESSORS_ONLN);
        helpers = 0;
        for (int i = 1; i < n && i < 4; i++) { pthread_t t; if (!pthread_create(&t, 0, helper, 0)) { pthread_detach(t); helpers++; } }
    }
    if (!helpers) { f(); return; }
    work = f; busy = helpers;
    pthread_mutex_lock(&lock);
    round_no++;
    pthread_cond_broadcast(&go);
    pthread_mutex_unlock(&lock);
    f();
    for (int i = 0; busy; i++) if (i < 20000) breathe(); else usleep(50);
}
static void together(int step, int many) {
    job.step = step; job.next = 0;
    if (many) everybody(share_work); else share_work();
}

static int new_from, new_to;
int video_changed(int *from, int *to) { *from = new_from; *to = new_to; return new_to > new_from; }
void video_image(u32 **out, int *w, int *h) {
    static u32 buf[SCREEN_H * MAX_HD * SCREEN_W * MAX_HD];
    static u16 small[SCREEN_H][SCREEN_W];
    static struct { int S, smooth, lcd, raster, blend, corners; } was;
    static u8 was_fine[SCREEN_H];
    int S = screen_hd, W = SCREEN_W * S, H = SCREEN_H * S, all = was.S != S || was.smooth != smooth || was.lcd != lcd || was.raster != raster || was.blend != blend || was.corners != video_corners, count = 0;
    /* Eine Zeile haengt von zwei Nachbarzeilen ab, ein Farbverlauf von zwei Streifen */
    int reach = S == 1 ? video_corners : blend ? 2 * THIN + 2 : smooth ? 2 : 0;
    u8 fresh[SCREEN_H];
    tiny = small;
    was.S = S; was.smooth = smooth; was.lcd = lcd; was.raster = raster; was.blend = blend; was.corners = video_corners;
    colors();
    for (int y = 0; y < SCREEN_H; y++) {
        u16 row[SCREEN_W];
        const u16 *line = screen + (size_t)y * S * W;
        if (S == 1 || !screen_fine[y]) memcpy(row, line, sizeof row);
        else for (int x = 0; x < SCREEN_W; x++) row[x] = line[(size_t)(S / 2) * W + x * S + S / 2];
        fresh[y] = all || (S > 1 && (screen_fine[y] || was_fine[y])) || memcmp(row, small[y], sizeof row);
        if (fresh[y]) memcpy(small[y], row, sizeof row);
        was_fine[y] = screen_fine[y];
    }
    memset(job.redo, 0, sizeof job.redo);
    for (int y = 0; y < SCREEN_H; y++) if (fresh[y]) for (int k = y - reach; k <= y + reach; k++) if (k >= 0 && k < SCREEN_H) job.redo[k] = 1;
    new_from = SCREEN_H; new_to = 0;
    for (int y = 0; y < SCREEN_H; y++) if (job.redo[y]) { if (y < new_from) new_from = y; new_to = y + 1; count++; }
    new_from *= S; new_to *= S;
    if (new_from > new_to) new_from = new_to = 0;
    if (count) {
        job.buf = buf; job.S = S; job.W = W;
        if (smooth && S > 1) blocks_ready(S);
        together(0, S > 1 && count > 8);
        if (blend && S > 1) together(1, count > 8);
        if (raster && S > 1) together(2, count > 8);
    }
    *out = buf; *w = W; *h = H;
}

#include <stdlib.h>
#include "pack.h"
#define CLEAR 0x8000u
int pack_scale, pack_on;
static Image *table;                    /* offen adressiert */
static u32 table_size, n_images;
static const char *dump_path;
static const Image none;

static Image *find(u64 key) {
    if (!table_size) return 0;
    u32 i = key & (table_size - 1);
    while (table[i].key && table[i].key != key) i = (i + 1) & (table_size - 1);
    return &table[i];
}
static void add(Image n) {
    if ((n_images + 1) * 2 > table_size) {
        Image *old = table;
        u32 was = table_size;
        table_size = was ? was * 2 : 4096;
        table = calloc(table_size, sizeof *table);
        for (u32 i = 0; i < was; i++) if (old[i].key) *find(old[i].key) = old[i];
        free(old);
    }
    *find(n.key) = n;
    n_images++;
}
static u16 color(int i) { return ((u16 *)m.pal)[i] & 0x7FFF; }
/* Nachschlagen; beim Mitschneiden Unbekanntes aufnehmen. Einfarbiges lohnt nicht */
static const Image *known(const u16 *px, int w, int h) {
    int n = w * h, same = 1;
    for (int i = 1; i < n && same; i++) same = px[i] == *px;
    if (same) return &none;
    u64 key = fnv(px, n * 2, FNV ^ w) | 1;
    Image *e = find(key);
    if (e && e->key) return e->w == w && e->h == h && e->px ? e : &none;
    if (dump_path) {
        u32 *full = malloc(n * 4);
        for (int i = 0; full && i < n; i++) { u32 c = px[i], r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31; full[i] = c & CLEAR ? 0 : 0xFF000000 | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2); }
        if (full) add((Image){key, w, h, 0, full});
    }
    return &none;
}
static void pixels(u32 at, int deep, int base, u16 *out, int wide) {
    const u8 *p = m.vram + at;
    for (int y = 0; y < 8; y++, out += wide) for (int x = 0; x < 8; x++) {
        u32 c = deep ? p[y * 8 + x] : p[y * 4 + (x >> 1)] >> (x & 1) * 4 & 15;
        out[x] = c ? color(base + c) : CLEAR;
    }
}
/* Je Bild und Kachel nur einmal rechnen */
const Image *pack_tile(u32 at, int deep, int pal) {
    static struct { u32 frame; const Image *i; } seen[2048][17];
    if (at > 0x10000 - (deep ? 64 : 32)) return 0;
    int k = deep ? 16 : pal;
    if (!seen[at >> 5][k].i || seen[at >> 5][k].frame != m.frame) {
        u16 px[64];
        pixels(at, deep, deep ? 0 : pal * 16, px, 8);
        seen[at >> 5][k].i = known(px, 8, 8);
        seen[at >> 5][k].frame = m.frame;
    }
    const Image *i = seen[at >> 5][k].i;
    return i->key ? i : 0;
}
const Image *pack_object(int n) {
    static const u8 W[4][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}, {8, 8, 8, 8}}, H[4][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}, {8, 8, 8, 8}};
    static struct { u32 frame; u16 a, b, c; const Image *i; } seen[128];
    const u16 *a = (u16 *)(m.oam + 8 * n);
    u16 ka = a[0] & 0xE000, kb = a[1] & 0xC000, kc = a[2] & 0xF3FF;
    if (!seen[n].i || seen[n].frame != m.frame || seen[n].a != ka || seen[n].b != kb || seen[n].c != kc) {
        static u16 px[64 * 64];
        int w = W[a[0] >> 14][a[1] >> 14], h = H[a[0] >> 14][a[1] >> 14], deep = a[0] >> 13 & 1, one = m.io[0] >> 6 & 1, tile = a[2] & 1023;
        for (int y = 0; y < h; y += 8) for (int x = 0; x < w; x += 8) {
            int t = (one ? tile + (y >> 3) * (w >> 3 << deep) : (deep ? tile & ~1 : tile) + (y >> 3) * 32) + (x >> 3 << deep);
            pixels(0x10000 + ((t & 1023) << 5), deep, 256 + (deep ? 0 : (a[2] >> 12) * 16), px + y * w + x, w);
        }
        seen[n].i = known(px, w, h);
        seen[n].frame = m.frame; seen[n].a = ka; seen[n].b = kb; seen[n].c = kc;
    }
    return seen[n].i->key ? seen[n].i : 0;
}
/* --- Dateien: "GBDP" Anzahl, je Bild Kennung, Breite, Hoehe, ARGB; "GBPK" Massstab Anzahl, ebenso --- */
int pack_dump(const char *path) { dump_path = path; pack_on = 1; return 1; }
int pack_dump_save(void) {
    if (!dump_path) return 1;
    FILE *f = fopen(dump_path, "wb");
    if (!f) return 0;
    u32 n = 0;
    for (u32 i = 0; i < table_size; i++) n += table[i].full != 0;
    fwrite("GBDP", 4, 1, f); fwrite(&n, 4, 1, f);
    for (u32 i = 0; i < table_size; i++) if (table[i].full) {
        fwrite(&table[i].key, 8, 1, f); fwrite(&table[i].w, 4, 1, f); fwrite(&table[i].h, 4, 1, f);
        fwrite(table[i].full, 4, table[i].w * table[i].h, f);
    }
    return !fclose(f);
}
int pack_load(const char *path) {
    size_t n, at = 12;
    u8 *d = res_read(path, &n);
    u32 count, scale;
    if (!d || n < 12 || memcmp(d, "GBPK", 4)) { free(d); return 0; }
    memcpy(&scale, d + 4, 4); memcpy(&count, d + 8, 4);
    if (scale < 1 || scale > MAX_HD) { free(d); return 0; }
    for (int pass = 0; pass < 2; pass++) {              /* erst pruefen, dann uebernehmen */
        at = 12;
        for (u32 i = 0; i < count; i++) {
            Image e = {0};
            u32 w, h;
            if (n - at < 16) { free(d); return 0; }
            memcpy(&e.key, d + at, 8); memcpy(&w, d + at + 8, 4); memcpy(&h, d + at + 12, 4);
            if (!e.key || w < 8 || w > 64 || h < 8 || h > 64 || (w | h) & 7 || (size_t)w * h * scale * scale * 4 > n - at - 16) { free(d); return 0; }
            size_t dots = (size_t)w * h * scale * scale;
            if (pass) {
                e.w = w; e.h = h; e.px = malloc(dots * 2);
                for (size_t k = 0; k < dots; k++) {
                    const u8 *c = d + at + 16 + k * 4;                  /* B G R A */
                    e.px[k] = c[3] < 128 ? CLEAR : c[2] >> 3 | c[1] >> 3 << 5 | c[0] >> 3 << 10;
                }
                add(e);
            } else if (at == 12 && table) { free(table); table = 0; table_size = n_images = 0; }       /* ein Mod ersetzt das eingebaute Paket */
            at += 16 + dots * 4;
        }
    }
    free(d);
    pack_scale = scale; pack_on = 1;
    return 1;
}

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "zip.h"
#define MOST (256u << 20)                    /* ausgepackt insgesamt */

static u32 crc(const u8 *p, size_t n) {
    static u32 t[256];
    if (!t[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; t[i] = c; }
    u32 c = ~0u;
    while (n--) c = t[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}
/* -- Deflate (RFC 1951) ------------------------------------------------ */
typedef struct { const u8 *in; size_t n, at; u32 hold; int have, bad; u8 *out; size_t size, pos; } Inf;
typedef struct { u16 count[16], sym[288]; } Huff;
static u32 bits(Inf *s, int n) {
    while (s->have < n) { if (s->at >= s->n) { s->bad = 1; return 0; } s->hold |= (u32)s->in[s->at++] << s->have; s->have += 8; }
    u32 v = s->hold & ((1u << n) - 1);
    s->hold >>= n; s->have -= n;
    return v;
}
static int huff(Huff *h, const u8 *len, int n) {      /* 0: Code ist ueberbelegt */
    u16 at[16] = {0};
    int left = 1;
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int l = 1; l < 16; l++) { left = left * 2 - h->count[l]; if (left < 0) return 0; }
    for (int l = 1; l < 15; l++) at[l + 1] = at[l] + h->count[l];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[at[len[i]]++] = i;
    return 1;
}
static int symbol(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= bits(s, 1);
        if (s->bad) return -1;
        int c = h->count[l];
        if (code - first < c) return h->sym[index + code - first];
        index += c; first = (first + c) << 1; code <<= 1;
    }
    s->bad = 1;
    return -1;
}
static int inflate(const u8 *in, size_t n, u8 *out, size_t size) {
    static const u16 lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258}, dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const u8 lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0}, dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13}, order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    Inf s = {.in = in, .n = n, .out = out, .size = size};
    for (int last = 0; !last && !s.bad;) {
        last = bits(&s, 1);
        int kind = bits(&s, 2);
        if (kind == 0) {
            s.hold = 0; s.have = 0;
            if (s.at + 4 > n) return 0;
            u32 len = in[s.at] | in[s.at + 1] << 8, inv = in[s.at + 2] | in[s.at + 3] << 8;
            s.at += 4;
            if ((len ^ inv) != 0xFFFF || s.at + len > n || s.pos + len > size) return 0;
            memcpy(out + s.pos, in + s.at, len);
            s.pos += len; s.at += len;
            continue;
        }
        if (kind == 3 || s.bad) return 0;
        u8 len[320] = {0};
        Huff lit, dist;
        int nl = 288, nd = 30;
        if (kind == 1) { for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; memset(len + 288, 5, 30); }
        else {
            nl = bits(&s, 5) + 257; nd = bits(&s, 5) + 1;
            int nc = bits(&s, 4) + 4;
            if (nl > 286 || nd > 30) return 0;
            for (int i = 0; i < nc; i++) len[order[i]] = bits(&s, 3);
            if (s.bad || !huff(&lit, len, 19)) return 0;
            memset(len, 0, sizeof len);
            for (int i = 0; i < nl + nd;) {
                int c = symbol(&s, &lit), prev = 0, rep = 1;
                if (c < 0) return 0;
                if (c < 16) prev = c;
                else if (c == 16) { if (!i) return 0; prev = len[i - 1]; rep = 3 + bits(&s, 2); }
                else rep = c == 17 ? 3 + bits(&s, 3) : 11 + bits(&s, 7);
                if (s.bad || i + rep > nl + nd) return 0;
                while (rep--) len[i++] = prev;
            }
        }
        if (!huff(&lit, len, nl) || !huff(&dist, len + nl, nd)) return 0;
        for (;;) {
            int c = symbol(&s, &lit);
            if (c < 0) return 0;
            if (c < 256) { if (s.pos >= size) return 0; out[s.pos++] = c; continue; }
            if (c == 256) break;
            if ((c -= 257) >= 29) return 0;
            u32 l = lbase[c] + bits(&s, lext[c]);
            int d = symbol(&s, &dist);
            if (d < 0 || d >= 30) return 0;
            u32 back = dbase[d] + bits(&s, dext[d]);
            if (s.bad || back > s.pos || s.pos + l > size) return 0;
            for (; l--; s.pos++) out[s.pos] = out[s.pos - back];
        }
    }
    return !s.bad && s.pos == size;
}
/* -- Lesen ------------------------------------------------------------- */
static u32 le(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | p[n]; return v; }
void zip_free(Zip *z) { for (int i = 0; i < z->n; i++) free(z->file[i].data); free(z->file); z->file = 0; z->n = 0; }
const ZipFile *zip_find(const Zip *z, const char *name) { for (int i = 0; i < z->n; i++) if (!strcmp(z->file[i].name, name)) return &z->file[i]; return 0; }
static const char *unzip(const u8 *d, size_t n, Zip *z) {
    size_t end = n < 22 ? 0 : n - 22, total = 0;
    if (n < 22) return "Keine ZIP-Datei";
    while (le(d + end, 4) != 0x06054B50) { if (!end || n - end > 65600) return "Keine ZIP-Datei"; end--; }
    u32 count = le(d + end + 10, 2);
    size_t at = le(d + end + 16, 4);
    if (count > 8000) return "Zu viele Dateien im ZIP";
    z->file = calloc(count + 1, sizeof *z->file);
    for (u32 i = 0; z->file && i < count; i++) {
        if (at + 46 > n || le(d + at, 4) != 0x02014B50) return "ZIP ist beschädigt";
        u32 flags = le(d + at + 8, 2), kind = le(d + at + 10, 2), sum = le(d + at + 16, 4), packed = le(d + at + 20, 4), size = le(d + at + 24, 4), nl = le(d + at + 28, 2);
        size_t from = le(d + at + 42, 4), next = at + 46 + nl + le(d + at + 30, 2) + le(d + at + 32, 2);
        if (next > n || from + 30 > n) return "ZIP ist beschädigt";
        ZipFile *f = &z->file[z->n];
        if (nl < sizeof f->name && d[at + 46 + nl - 1] != '/' && nl) {
            from += 30 + le(d + from + 26, 2) + le(d + from + 28, 2);
            if (flags & 1 || (kind && kind != 8)) return "ZIP ist verschlüsselt oder unbekannt gepackt";
            if (from > n || packed > n - from || (!kind && packed != size)) return "ZIP ist beschädigt";
            if (size > MOST || (total += size) > MOST) return "ZIP ist zu groß";
            if (!(f->data = malloc((size_t)size + 1))) return "Kein Speicher frei";
            z->n++;
            memcpy(f->name, d + at + 46, nl);
            f->size = size;
            if (kind) { if (!inflate(d + from, packed, f->data, size)) return "ZIP ist beschädigt"; } else memcpy(f->data, d + from, size);
            if (crc(f->data, size) != sum) return "ZIP ist beschädigt";
        }
        at = next;
    }
    return z->file ? 0 : "Kein Speicher frei";
}
const char *zip_read(const char *path, Zip *z) {
    *z = (Zip){0};
    FILE *f = fopen(path, "rb");
    if (!f) return "Datei nicht lesbar";
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    u8 *d = n > 0 && n <= (long)MOST ? malloc(n) : 0;
    const char *err = !d ? "Keine ZIP-Datei" : fread(d, 1, n, f) != (size_t)n ? "Datei nicht lesbar" : unzip(d, n, z);
    fclose(f);
    free(d);
    if (err) zip_free(z);
    return err;
}
/* -- Schreiben --------------------------------------------------------- */
static void put(u8 *p, u32 v, int n) { while (n--) *p++ = v, v >>= 8; }
int zip_begin(ZipOut *o, const char *path) { *o = (ZipOut){.f = fopen(path, "wb")}; return o->ok = o->f != 0; }
void zip_add(ZipOut *o, const char *name, const u8 *data, size_t size) {
    size_t nl = strlen(name);
    long at = o->ok ? ftell(o->f) : 0;
    time_t now = time(0);
    struct tm *t = localtime(&now);
    u8 h[30] = {'P', 'K', 3, 4, 20, 0, 0, 8}, c[46] = {'P', 'K', 1, 2, 20, 0, 20, 0, 0, 8};
    put(h + 10, t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2, 2); put(h + 12, (t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 | t->tm_mday, 2);
    put(h + 14, crc(data, size), 4); put(h + 18, size, 4); put(h + 22, size, 4); put(h + 26, nl, 2);
    memcpy(c + 10, h + 8, 20); put(c + 42, at, 4);
    u8 *d = o->ok ? realloc(o->dir, o->dir_size + 46 + nl) : 0;
    if (!d) { o->ok = 0; return; }
    o->dir = d;
    memcpy(d + o->dir_size, c, 46); memcpy(d + o->dir_size + 46, name, nl);
    o->dir_size += 46 + nl; o->n++;
    if (fwrite(h, 30, 1, o->f) != 1 || fwrite(name, 1, nl, o->f) != nl || fwrite(data, 1, size, o->f) != size) o->ok = 0;
}
int zip_end(ZipOut *o) {
    if (!o->f) return 0;
    u8 e[22] = {'P', 'K', 5, 6};
    put(e + 8, o->n, 2); put(e + 10, o->n, 2); put(e + 12, o->dir_size, 4); put(e + 16, ftell(o->f), 4);
    if (o->ok && ((o->dir_size && fwrite(o->dir, o->dir_size, 1, o->f) != 1) || fwrite(e, 22, 1, o->f) != 1)) o->ok = 0;
    if (fclose(o->f)) o->ok = 0;
    free(o->dir);
    return o->ok;
}

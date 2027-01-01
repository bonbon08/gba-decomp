#define _GNU_SOURCE
/* Mods: je Ordner eine mod.txt, dazu wahlweise Aenderungen am Modul (*.patch) und ein Grafikpaket (pack.bin).
 * Das Modul im Programm und die Spielstaende bleiben unveraendert; geaendert wird nur die Kopie im Speicher. */
#include <dirent.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "gba.h"
#include "mods.h"
#include "cube.h"
#include "pack.h"
#include "recomp.h"
#include "zip.h"

Mod mods[MODS];
int n_mods;
u64 mods_hash;

static void folder(char *out, int max) {
    int n = snprintf(out, max, "%s/mods", data_dir() ? data_dir() : ".");
    mkdir(out, 0755);
    snprintf(out + n, max - n, "/%016llx", (unsigned long long)rom_id());
    mkdir(out, 0755);
}
/* -- Speicheraenderungen ----------------------------------------------- */
typedef struct { u32 at, if_at; u8 n, if_n, old[64], new[64], when[16]; int patch; } Rule;
static Rule *rule;
static int n_rules;
static int hex(const char *h, u8 *out, int max) {      /* -1: keine gueltige Bytefolge */
    int n = 0;
    unsigned b;
    size_t len = strspn(h, "0123456789abcdefABCDEF");
    if (h[len] || !len || len & 1 || len / 2 > (size_t)max) return -1;
    for (; *h; h += 2) { sscanf(h, "%2x", &b); out[n++] = b; }
    return n;
}
static const char *rule_line(const char *line) {
    char kind[12], a[140], b[140], c[40];
    unsigned at, when = 0;
    Rule r = {0};
    int n = sscanf(line, "%11s %x %139s %139s", kind, &at, a, b);
    if (n < 1 || (strcmp(kind, "patch") && strcmp(kind, "poke"))) return 0;
    r.patch = kind[1] == 'a';
    if (r.patch) {
        int o = n == 4 ? hex(a, r.old, 64) : -1, w = n == 4 ? hex(b, r.new, 64) : -1;
        if (o < 1 || o != w) return "patch braucht ADRESSE ALT NEU mit gleich vielen Bytes";
        r.n = o;
    } else {
        int w = n >= 3 ? hex(a, r.new, 64) : -1;
        if (w < 1) return "poke braucht ADRESSE BYTES";
        r.n = w;
        if (n == 4) {
            int k = sscanf(line, "%*s %*x %*s wenn %x %39s", &when, c) == 2 ? hex(c, r.when, 16) : -1;
            if (k < 1 || !ram_at(when, k)) return "Bedingung heißt: wenn ADRESSE BYTES";
            r.if_at = when; r.if_n = k;
        }
    }
    if (!ram_at(at, r.n)) return "Adresse liegt nicht im Arbeitsspeicher (02000000-0203ffff, 03000000-03007fff)";
    r.at = at;
    Rule *more = realloc(rule, (n_rules + 1) * sizeof *rule);
    if (!more) return "Kein Speicher frei";
    rule = more; rule[n_rules++] = r;
    mods_hash = fnv(&r, sizeof r, mods_hash ? mods_hash : FNV);
    return 0;
}
void mods_frame(void) {
    for (const Rule *r = rule; r < rule + n_rules; r++) {
        u8 *to = ram_at(r->at, r->n);
        if (r->patch ? memcmp(to, r->old, r->n) : r->if_n && memcmp(ram_at(r->if_at, r->if_n), r->when, r->if_n)) continue;
        if (!memcmp(to, r->new, r->n)) continue;
        memcpy(to, r->new, r->n);
        code_written(r->at & ~1u, (r->n + (r->at & 1) + 1) & ~1u);      /* vielleicht war es Programm */
    }
}
/* -- Aenderungen am Modul: "GBAPATCH", Kennung des Originals, dann je Stueck Stelle, Laenge, Daten ----- */
static const char *patch_rom(const char *path) {
    FILE *f = fopen(path, "rb");
    char magic[8];
    u64 id;
    u32 h[2];
    if (!f) return "Moduländerung nicht lesbar";
    const char *err = fread(magic, 8, 1, f) != 1 || memcmp(magic, "GBAPATCH", 8) || fread(&id, 8, 1, f) != 1 ? "Moduländerung ist beschädigt" : 0;
    fseek(f, 0, SEEK_END);
    long end = ftell(f);
    if (!err && id != rom_id()) err = "Moduländerung passt nicht zu diesem Modul";
    for (int pass = 0; !err && pass < 2; pass++) {              /* erst pruefen, dann aendern */
        long at = 16;
        while (!err && at < end) {
            fseek(f, at, SEEK_SET);
            if (fread(h, 8, 1, f) != 1 || h[0] > 0x2000000 || h[1] > 0x2000000 - h[0] || end - at - 8 < (long)h[1]) err = "Moduländerung ist beschädigt";
            else if (pass) {
                if (fread(rom + h[0], 1, h[1], f) != h[1]) err = "Moduländerung ist beschädigt";
                if (h[0] + h[1] > rom_size) rom_size = h[0] + h[1];
                recomp_rom_changed(0x08000000 + h[0], h[1]);
                mods_hash = fnv(rom + h[0], h[1], fnv(h, 8, mods_hash ? mods_hash : FNV));
            }
            at += 8 + h[1];
        }
    }
    fclose(f);
    return err;
}
static int is_patch(const struct dirent *e) { size_t n = strlen(e->d_name); return *e->d_name != '.' && n > 6 && n < 200 && !strcmp(e->d_name + n - 6, ".patch"); }
/* -- mod.txt ----------------------------------------------------------- */
static const char *read_mod(const char *dir, Mod *m, int use) {
    char p[1400], line[400];
    unsigned long long id;
    int any = 0, fits = 0;
    const char *err = 0;
    snprintf(p, sizeof p, "%s/mod.txt", dir);
    FILE *f = fopen(p, "r");
    if (!f) return "mod.txt fehlt";
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "name ", 5)) snprintf(m->name, sizeof m->name, "%.59s", line + 5);
        else if (!strncmp(line, "info ", 5)) snprintf(m->info, sizeof m->info, "%.159s", line + 5);
        else if (sscanf(line, "id %llx", &id) == 1) any = 1, fits |= id == rom_id();
#ifndef NO_CUBE
        else if (!strcmp(line, "raum3d")) { if (use) cube_mod = 1; }
#endif
        else if (use && !err) err = rule_line(line);
    }
    fclose(f);
    return any && !fits ? "Gehört zu einem anderen Spiel oder einer anderen Fassung" : err;
}
const char *mod_load(const char *dir) {
    char p[1400];
    Mod info = {0};
    const char *err = read_mod(dir, &info, 0);
    if (!err) err = read_mod(dir, &info, 1);
    struct dirent **e;
    int n = err ? 0 : scandir(dir, &e, is_patch, alphasort);
    for (int k = 0; k < n; k++) { snprintf(p, sizeof p, "%s/%s", dir, e[k]->d_name); if (!err) err = patch_rom(p); free(e[k]); }
    if (n > 0 || (!n && !err)) free(e);
    snprintf(p, sizeof p, "%s/pack.bin", dir);
    if (!err && !access(p, R_OK) && !pack_load(p)) err = "Grafikpaket nicht lesbar";
    return err;
}
static void path_of(const Mod *m, char *out, int max) { char d[1000]; folder(d, sizeof d); snprintf(out, max, "%s/%s", d, m->dir); }
static int by_name(const void *a, const void *b) { return strcasecmp(((const Mod *)a)->dir, ((const Mod *)b)->dir); }
void mods_scan(void) {
    char dir[1000], p[1400], line[200];
    folder(dir, sizeof dir);
    n_mods = 0;
    DIR *d = opendir(dir);
    for (struct dirent *e; d && n_mods < MODS && (e = readdir(d));) {
        if (*e->d_name == '.' || strlen(e->d_name) >= sizeof mods[0].dir) continue;
        snprintf(p, sizeof p, "%s/%s/mod.txt", dir, e->d_name);
        if (access(p, R_OK)) continue;
        Mod *m = &mods[n_mods++];
        *m = (Mod){0};
        snprintf(m->dir, sizeof m->dir, "%s", e->d_name);
        snprintf(m->name, sizeof m->name, "%.59s", e->d_name);
        path_of(m, p, sizeof p);
        m->problem = read_mod(p, m, 0);
    }
    if (d) closedir(d);
#ifndef NO_CUBE
    int own = 1;                                /* ein Ordner gleichen Namens geht vor */
    for (int i = 0; i < n_mods; i++) own &= strcasecmp(mods[i].dir, "3d-modus") != 0;
    if (own && n_mods < MODS) mods[n_mods++] = (Mod){.dir = "3d-modus", .name = "3D-Modus", .info = "Danach unter Einstellungen: 3D-Modus, Blick, Licht.", .built_in = 1};
#endif
    qsort(mods, n_mods, sizeof *mods, by_name);
    snprintf(p, sizeof p, "%s/aktiv.txt", dir);
    FILE *f = fopen(p, "r");
    while (f && fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; for (int i = 0; i < n_mods; i++) if (!strcmp(mods[i].dir, line)) mods[i].on = 1; }
    if (f) fclose(f);
}
int mods_active(void) { int n = 0; for (int i = 0; i < n_mods; i++) n += mods[i].on; return n; }
static void write_active(void) {
    char p[1100];
    folder(p, sizeof p - 12);
    strcat(p, "/aktiv.txt");
    FILE *f = fopen(p, "w");
    for (int i = 0; f && i < n_mods; i++) if (mods[i].on) fprintf(f, "%s\n", mods[i].dir);
    if (!f || fclose(f)) perror(p);
}
void mods_toggle(int i) { mods[i].on ^= 1; write_active(); }
void mods_load(void) {
    char p[1400];
    mods_scan();
#ifndef NO_CUBE
    cube_mod = 0;
#endif
    for (int i = 0; i < n_mods; i++) if (mods[i].on) {
#ifndef NO_CUBE
        if (mods[i].built_in) { cube_mod = 1; continue; }
#endif
        if (!mods[i].problem) { path_of(&mods[i], p, sizeof p); mods[i].problem = mod_load(p); }
        if (mods[i].problem) fprintf(stderr, "Mod %s: %s\n", mods[i].name, mods[i].problem);
    }
}
/* -- Einrichten -------------------------------------------------------- */
static int drop(const char *p, const struct stat *i, int kind, struct FTW *w) { (void)i; (void)kind; (void)w; return remove(p); }
static void remove_tree(const char *p) { nftw(p, drop, 8, FTW_DEPTH | FTW_PHYS); }
static int harmless(const char *n) {         /* bleibt im Ordner? */
    int deep = 0;
    if (!*n || *n == '/' || strlen(n) > 200) return 0;
    for (const char *s = n;; s++) {
        if (s == n || s[-1] == '/') if (*s == '.' || *s == '/' || !*s) return 0;
        if (!*s) return deep < 4;
        if (*s == '\\' || (u8)*s < 32) return 0;
        deep += *s == '/';
    }
}
static int store(const char *root, const char *name, const u8 *data, size_t n) {
    char p[1400];
    if (snprintf(p, sizeof p, "%s/%s", root, name) >= (int)sizeof p) return 0;
    for (char *s = p + strlen(root) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
    FILE *f = fopen(p, "wb");
    int ok = f && fwrite(data, 1, n, f) == n;
    return f && !fclose(f) && ok;
}
static char copy_from[1000], copy_to[1200];
static size_t copied;
static int copy(const char *p, const struct stat *st, int kind, struct FTW *w) {
    (void)w;
    const char *rel = p + strlen(copy_from);
    while (*rel == '/') rel++;
    if (kind != FTW_F || !harmless(rel)) return 0;
    if ((copied += st->st_size) > 256u << 20) return 1;
    FILE *f = fopen(p, "rb");
    u8 *d = malloc(st->st_size + 1);
    int ok = f && d && fread(d, 1, st->st_size, f) == (size_t)st->st_size && store(copy_to, rel, d, st->st_size);
    if (f) fclose(f);
    free(d);
    return !ok;
}
const char *mod_install(const char *path, char *name, int max) {
    char dir[1000], to[1200], id[80];
    struct stat st;
    const char *err = 0, *s = strrchr(path, '/');
    int n = 0;
    s = s ? s + 1 : path;
    for (; *s && n < 60; s++) { if ((u8)*s < 33 || strchr("/\\:*?\"<>|", *s)) id[n++] = '_'; else if (n || *s != '.') id[n++] = *s; }
    id[n] = 0;
    if (n > 4 && !strcasecmp(id + n - 4, ".zip")) id[n - 4] = 0;
    if (!*id || stat(path, &st)) return "Datei nicht lesbar";
    folder(dir, sizeof dir);
    snprintf(copy_to, sizeof copy_to, "%s/.neu", dir);
    remove_tree(copy_to);
    mkdir(copy_to, 0755);
    if (S_ISDIR(st.st_mode)) {
        snprintf(copy_from, sizeof copy_from, "%s", path);
        copied = 0;
        if (nftw(path, copy, 8, FTW_PHYS)) err = "Mod ließ sich nicht kopieren";
    } else {
        Zip z;
        if (!(err = zip_read(path, &z))) {
            size_t skip = 0, at = ~(size_t)0;            /* oft steckt alles in einem Ordner */
            for (int i = 0; i < z.n; i++) { size_t l = strlen(z.file[i].name); if (l >= 7 && !strcmp(z.file[i].name + l - 7, "mod.txt") && (l == 7 || z.file[i].name[l - 8] == '/') && l - 7 < at) at = skip = l - 7; }
            const char *prefix = 0;
            for (int i = 0; i < z.n; i++) if (strlen(z.file[i].name) == skip + 7 && !strcmp(z.file[i].name + skip, "mod.txt")) prefix = z.file[i].name;
            if (!prefix) err = "mod.txt fehlt";
            for (int i = 0; i < z.n && !err; i++) {
                const char *nm = z.file[i].name;
                if (strncmp(nm, prefix, skip) || !harmless(nm + skip)) continue;
                if (!store(copy_to, nm + skip, z.file[i].data, z.file[i].size)) err = "Datei nicht schreibbar";
            }
            zip_free(&z);
        }
    }
    Mod m = {0};
    if (!err) err = read_mod(copy_to, &m, 0);
    if (err) { remove_tree(copy_to); return err; }
    snprintf(to, sizeof to, "%s/%s", dir, id);
    remove_tree(to);                                    /* neue Fassung eines Mods ersetzt die alte */
    if (rename(copy_to, to)) return "Datei nicht schreibbar";
    mods_scan();
    for (int i = 0; i < n_mods; i++) if (!strcmp(mods[i].dir, id)) { mods[i].on = 1; snprintf(name, max, "%s", mods[i].name); }
    write_active();
    return 0;
}

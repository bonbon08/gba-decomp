#define _GNU_SOURCE
/* Spielstaende als eine ZIP-Datei mitnehmen: Speicherplaetze und der Spielstand des Moduls */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "gba.h"
#include "platform.h"
#include "mods.h"
#include "link.h"
#include "profile.h"
#include "zip.h"
#define LABEL "gbadecomp-spielstaende.txt"

static const char *title(void) { static char t[80]; rom_title(t, sizeof t); return t; }
/* 1: Speicherplatz, 2: Spielstand des Moduls, 0: hat hier nichts verloren. In Archiven steht immer die blosse Kennung davor */
static const char *plain(void) { static char s[20]; snprintf(s, sizeof s, "%016llx", (unsigned long long)rom_id()); return s; }
static int belongs(const char *n, const char *base) {
    char want[60];
    for (int i = 0; i < 10; i++) { snprintf(want, sizeof want, "%s.%d.state", base, i); if (!strcmp(n, want)) return 1; }
    snprintf(want, sizeof want, "%s.sav", base);
    return strcmp(n, want) ? 0 : 2;
}
static int each(int (*f)(const char *dir, const char *name, void *), void *arg) {
    int n = 0;
    DIR *d = data_dir() ? opendir(data_dir()) : 0;
    for (struct dirent *e; d && (e = readdir(d));) if (belongs(e->d_name, save_base())) n += f(data_dir(), e->d_name, arg);
    if (d) closedir(d);
    return n;
}
static int count(const char *dir, const char *name, void *arg) { (void)dir; (void)name; (void)arg; return 1; }
static int add(const char *dir, const char *name, void *arg) {
    char p[1400];
    ZipOut *z = arg;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) { z->ok = 0; return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    u8 *d = malloc(n + 1);
    if (d && fread(d, 1, n, f) == (size_t)n) { char as[60]; snprintf(as, sizeof as, "%s%s", plain(), name + strlen(save_base())); zip_add(z, as, d, n); } else z->ok = 0;
    fclose(f); free(d);
    return 1;
}
const char *saves_export(const char *path) {
    char text[300], tmp[1200];
    ZipOut z;
    save_flush();
    if (!each(count, 0)) return "Es gibt noch keine Spielstände";
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    if (!zip_begin(&z, tmp)) return "Datei nicht schreibbar";
    int n = snprintf(text, sizeof text, "name %.200s\nid %016llx\n", title(), (unsigned long long)rom_id());
    zip_add(&z, LABEL, (u8 *)text, n);
    each(add, &z);
    if (!zip_end(&z) || file_replace(tmp, path)) { remove(tmp); return "Datei nicht schreibbar"; }
    return 0;
}
static int label_id(const Zip *z, unsigned long long *id) {
    const ZipFile *l = zip_find(z, LABEL);
    char text[600] = "";
    if (!l) return 0;
    memcpy(text, l->data, l->size < 599 ? l->size : 599);
    const char *d = strstr(text, "\nid ");
    return d && sscanf(d, "\nid %llx", id) == 1;
}
/* Eine einzelne .sav, wie sie andere Programme und Lesegeraete schreiben, zaehlt als Archiv mit nur dieser Datei */
static int bare(const char *path) { size_t n = strlen(path); return n > 4 && !strcasecmp(path + n - 4, ".sav"); }
static const char *read_bare(const char *path, Zip *z) {
    *z = (Zip){0};
    FILE *f = fopen(path, "rb");
    if (!f) return "Datei nicht lesbar";
    u8 *d = malloc(131073);
    size_t n = d ? fread(d, 1, 131073, f) : 0;
    fclose(f);
    z->file = calloc(1, sizeof *z->file);
    if (!d || !z->file) { free(d); return "Kein Speicher frei"; }
    snprintf(z->file[0].name, sizeof z->file[0].name, "%016llx.sav", (unsigned long long)rom_id());
    z->file[0].data = d; z->file[0].size = n; z->n = 1;
    return 0;
}
int is_saves(const char *path) {
    if (bare(path)) return 1;
    Zip z;
    unsigned long long id;
    if (zip_read(path, &z)) return 0;
    int ok = label_id(&z, &id);
    zip_free(&z);
    return ok;
}
/* Vorhandenes wird vorher gesichert. Speicherplaetze, die das Archiv nicht enthaelt, bleiben; der Spielstand des Moduls wird ersetzt */
const char *saves_import(const char *path, char *what, int max) {
    Zip z;
    unsigned long long id = 0;
    char dir[1000], p[1400], tmp[1410], when[40];
    int slots = 0, own = 0;
    *what = 0;
    int single = bare(path);
    const char *err = single ? read_bare(path, &z) : zip_read(path, &z);
    if (err) return err;
    if (single) ;
    else if (!label_id(&z, &id)) err = "Keine Spielstände von gbadecomp";
    else if (id != rom_id()) err = "Gehört zu einem anderen Spiel oder einer anderen Fassung";
    for (int i = 0; i < z.n && !err; i++) {
        const ZipFile *f = &z.file[i];
        int kind = belongs(f->name, plain());
        if (kind == 1 && !state_fits(f->data, f->size)) err = "Ein Speicherstand ist beschädigt oder stammt von einer anderen Programmfassung";
        if (kind == 2 && f->size != 512 && f->size != 8192 && f->size != 32768 && f->size != 65536 && f->size != 131072) err = "Der Spielstand des Moduls ist beschädigt";
        slots += kind == 1; own += kind == 2;
    }
    if (!err && !slots && !own) err = "Das Archiv enthält keine Spielstände";
    save_flush();
    snprintf(dir, sizeof dir, "%s", data_dir() ? data_dir() : ".");
    if (!err && each(count, 0)) {
        time_t t = time(0);
        strftime(when, sizeof when, "%Y%m%d-%H%M%S", localtime(&t));
        snprintf(p, sizeof p, "%s/%016llx.sicherung-%s.zip", dir, (unsigned long long)rom_id(), when);
        if (saves_export(p)) err = "Vorhandene Stände ließen sich nicht sichern, nichts geändert";
    }
    if (!err && own) save_mine(0);
    for (int i = 0; i < z.n && !err; i++) {
        const ZipFile *f = &z.file[i];
        if (!belongs(f->name, plain())) continue;
        snprintf(p, sizeof p, "%s/%s%s", dir, save_base(), f->name + strlen(plain()));
        snprintf(tmp, sizeof tmp, "%s.neu", p);
        FILE *o = fopen(tmp, "wb");
        int ok = o && fwrite(f->data, 1, f->size, o) == f->size;
        if (o && fclose(o)) ok = 0;
        if (!ok || file_replace(tmp, p)) err = "Datei nicht schreibbar";
    }
    zip_free(&z);
    save_mine(1);
    if (!err) snprintf(what, max, "%d Speicherplätze%s", slots, own ? " und der Spielstand des Moduls" : "");
    return err;
}
/* -- wohin damit? ------------------------------------------------------ */
void export_folder(char *out, int max) {
#ifdef HANDHELD                                /* auf die Speicherkarte, von dort kommt man am PC heran */
    if (!access("/media/sdcard", W_OK)) { snprintf(out, max, "/media/sdcard"); return; }
#endif
    const char *home = getenv("HOME"), *cfg = getenv("XDG_CONFIG_HOME");
    char p[1000], line[1000];
    struct stat st;
    if (!home) home = ".";
    if (cfg && *cfg) snprintf(p, sizeof p, "%s/user-dirs.dirs", cfg); else snprintf(p, sizeof p, "%s/.config/user-dirs.dirs", home);
    snprintf(out, max, "%s/Downloads", home);
    FILE *f = fopen(p, "r");
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "XDG_DOWNLOAD_DIR=\"", 18)) {
        char *v = line + 18;
        v[strcspn(v, "\"\n")] = 0;
        if (!strncmp(v, "$HOME", 5)) snprintf(out, max, "%s%s", home, v + 5); else if (*v == '/') snprintf(out, max, "%s", v);
    }
    if (f) fclose(f);
    if (stat(out, &st) || !S_ISDIR(st.st_mode)) snprintf(out, max, "%s", home);
}
void short_name(char *out, int max) {
    const char *s = title();
    int n = 0;
    for (; *s && n < max - 1 && n < 40; s++) { int ok = (*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z'); if (ok) out[n++] = *s; else if (n && out[n - 1] != '_') out[n++] = '_'; }
    out[n] = 0;
}
int saves_default_path(char *out, int max) {
    char dir[900], name[60], when[40];
    time_t t = time(0);
    export_folder(dir, sizeof dir);
    short_name(name, sizeof name);
    strftime(when, sizeof when, "%Y-%m-%d_%H%M%S", localtime(&t));
    return snprintf(out, max, "%s/%s_Spielstaende_%s.zip", dir, name, when) < max;
}
static char find_dir[900];
static int newer(const struct dirent **a, const struct dirent **b) {
    char p[1300];
    struct stat x = {0}, y = {0};
    snprintf(p, sizeof p, "%s/%s", find_dir, (*a)->d_name); stat(p, &x);
    snprintf(p, sizeof p, "%s/%s", find_dir, (*b)->d_name); stat(p, &y);
    return (y.st_mtime > x.st_mtime) - (y.st_mtime < x.st_mtime);
}
static int named(const struct dirent *e) {
    char name[60];
    size_t n = strlen(e->d_name);
    short_name(name, sizeof name);
    return n > 4 && n < 200 && !strncmp(e->d_name, name, strlen(name)) && strstr(e->d_name, "_Spielstaende") && !strcmp(e->d_name + n - 4, ".zip");
}
int saves_find(char list[][256], int most) {      /* nur die Namen; der Ordner ist der aus saves_default_path() */
    struct dirent **e;
    export_folder(find_dir, sizeof find_dir);
    int n = scandir(find_dir, &e, named, newer), k = 0;
    for (int i = 0; i < n; i++) { if (k < most) snprintf(list[k++], 256, "%s", e[i]->d_name); free(e[i]); }
    if (n >= 0) free(e);
    return k;
}

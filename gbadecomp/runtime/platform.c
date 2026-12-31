#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "platform.h"
#ifdef __SWITCH__
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <malloc.h>
#include <string.h>
#include <switch.h>
static int net_up;
static char self[512];
void platform_start(int argc, char **argv) {
    snprintf(self, sizeof self, "%s", argc && argv[0] ? argv[0] : "");
    mkdir("sdmc:/switch", 0755); mkdir("sdmc:/switch/gbadecomp", 0755); mkdir("sdmc:/switch/gbadecomp/tmp", 0755);
    setenv("HOME", "sdmc:/switch/gbadecomp", 1);            /* hierhin gehen exportierte Spielstaende */
    setenv("XDG_DATA_HOME", "sdmc:/switch", 1);
    setenv("XDG_CONFIG_HOME", "sdmc:/switch", 1);
    setenv("TMPDIR", "sdmc:/switch/gbadecomp/tmp", 1);
    net_up = R_SUCCEEDED(socketInitializeDefault());
    if (!freopen("sdmc:/switch/gbadecomp/meldungen.txt", "w", stderr)) return;
    setvbuf(stderr, 0, _IOLBF, 512);
}
void platform_end(void) { if (net_up) socketExit(); net_up = 0; fsdevCommitDevice("sdmc"); }
int platform_again(char **argv) {
    (void)argv;
    if (!*self || !envHasNextLoad() || R_FAILED(envSetNextLoad(self, self))) return 0;
    platform_end();
    exit(0);
}
/* newlib nennt diese Funktionen nur, ohne sie mitzuliefern */
long sysconf(int what) { (void)what; return 3; }           /* so viele Kerne bekommt ein Homebrew-Programm */
int posix_memalign(void **out, size_t align, size_t n) { return (*out = memalign(align, n)) ? 0 : ENOMEM; }
int nftw(const char *path, int (*f)(const char *, const struct stat *, int, struct FTW *), int depth, int flags) {
    struct stat st;
    struct FTW w = {0};
    char sub[1400];
    if (stat(path, &st)) return -1;
    int dir = S_ISDIR(st.st_mode), rc = 0;
    if ((!dir || !(flags & FTW_DEPTH)) && (rc = f(path, &st, dir ? FTW_D : FTW_F, &w))) return rc;
    if (!dir) return 0;
    DIR *d = opendir(path);
    char (*names)[256] = 0;                                /* erst lesen, dann loeschen */
    int n = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        void *more = realloc(names, (n + 1) * sizeof *names);
        if (!more) break;
        names = more;
        snprintf(names[n++], sizeof *names, "%s", e->d_name);
    }
    if (d) closedir(d);
    for (int i = 0; i < n && !rc; i++) if (snprintf(sub, sizeof sub, "%s/%s", path, names[i]) < (int)sizeof sub) rc = nftw(sub, f, depth, flags);
    free(names);
    return rc ? rc : flags & FTW_DEPTH ? f(path, &st, FTW_DP, &w) : 0;
}
unsigned platform_address(void) { return net_up ? gethostid() : 0; }
int file_replace(const char *from, const char *to) {
    char old[1200];
    if (!rename(from, to)) return 0;
    snprintf(old, sizeof old, "%s.alt", to);                /* das Dateisystem ersetzt nichts: altes erst beiseite legen */
    remove(old);
    int had = !rename(to, old);
    if (rename(from, to)) { if (had) rename(old, to); return -1; }
    if (had) remove(old);
    return 0;
}
int platform_lock(int f) { (void)f; return 1; }
/* Genau der Bildschirm: Handgeraet oder Fernseher. Beim Wechsel passt SDL ein Fenster mit SDL_WINDOW_RESIZABLE selbst an */
void platform_window(int *w, int *h) { int tv = appletGetOperationMode() == AppletOperationMode_Console; *w = tv ? 1920 : 1280; *h = tv ? 1080 : 720; }
#else
#include <sys/file.h>
int platform_lock(int f) { return !flock(f, LOCK_EX | LOCK_NB); }
void platform_start(int argc, char **argv) { (void)argc; (void)argv; }
void platform_end(void) {}
void platform_window(int *w, int *h) { *w = 960; *h = 640; }
int platform_again(char **argv) { execv("/proc/self/exe", argv); return 0; }
unsigned platform_address(void) { return 0; }
int file_replace(const char *from, const char *to) { return rename(from, to); }
#endif

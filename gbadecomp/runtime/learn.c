#define _GNU_SOURCE
/* Weiterlernen im fertigen Spiel: Mitschrift sichern, beim Start einbauen lassen und dazuladen.
 * Alles liegt im Datenordner unter gelernt/KENNUNG/; Programmdatei und Spielstaende werden nicht angefasst. */
#ifdef NO_LEARN
#include "learn.h"
int learn_needed(void) { return 0; }
int learn_build(void) { return 0; }
int learn_poll(char *text, int max) { (void)text; (void)max; return 0; }
void learn_stop(void) {}
int learn_load(void) { return 0; }
void learn_begin(void) {}
void learn_tick(void) {}
void learn_save(void) {}
#else
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "gba.h"
#include "learn.h"
#include "mods.h"
#include "recomp.h"

static char root[1000], here[1100], session[1200];
static pid_t child;
static int from_child = -1, saved_count;

static void folders(void) {
    if (*root) return;
    snprintf(root, sizeof root, "%.900s/gelernt", data_dir() ? data_dir() : ".");
    mkdir(root, 0755);
    snprintf(root + strlen(root), sizeof root - strlen(root), "/%016llx", (unsigned long long)rom_id());
    mkdir(root, 0755);
    snprintf(here, sizeof here, "%s/%016llx", root, build_id);
    mkdir(here, 0755);
}
static int any(const char *dir, const char *end) {
    DIR *d = opendir(dir);
    int n = 0;
    for (struct dirent *e; d && (e = readdir(d));) { size_t a = strlen(e->d_name), b = strlen(end); n += a > b && !strcmp(e->d_name + a - b, end); }
    if (d) closedir(d);
    return n;
}
int learn_needed(void) {
    char p[1200];
    if (mods_hash) return 0;                 /* geaendertes Modul: was dort laeuft, gehoert nicht zum Original */
    folders();
    snprintf(p, sizeof p, "%s/neu", root);
    if (any(p, ".txt")) return 1;
    snprintf(p, sizeof p, "%s/geprueft", here);
    if (!access(p, F_OK)) return 0;
    snprintf(p, sizeof p, "%s/alles.txt", root);     /* neue Programmfassung: hat eine aeltere schon etwas gelernt? */
    return !access(p, F_OK);
}
static int write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    int ok = f && (!n || fwrite(data, n, 1, f) == 1);
    if (f && fclose(f)) ok = 0;
    return ok;
}
int learn_build(void) {
    char dir[1150], p[1300];
    folders();
    snprintf(dir, sizeof dir, "%s/werkzeug", here); mkdir(dir, 0755);
    snprintf(p, sizeof p, "%s/gbadecomp", dir); mkdir(p, 0755);
    for (const Embedded *t = tools; t->name; t++) { snprintf(p, sizeof p, "%s/%s", dir, t->name); if (!write_file(p, t->data, t->end - t->data)) return 0; }
    snprintf(p, sizeof p, "%s/basis.bin", here);
    if (!recomp_describe(p)) return 0;
    snprintf(p, sizeof p, "%s/modul.bin", here);         /* loescht nachbau.py wieder */
    if (!write_file(p, rom, rom_size)) return 0;
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) return 0;
    child = fork();
    if (child < 0) { child = 0; close(fd[0]); close(fd[1]); return 0; }
    if (!child) {
        setpgid(0, 0);
        dup2(fd[1], 1);
        snprintf(p, sizeof p, "%s/bau.log", root);
        int log = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (log >= 0) dup2(log, 2);
        execlp("python3", "python3", "-I", "-B", "-X", "utf8", "-c", "import sys; sys.path.insert(0, sys.argv[1]); from gbadecomp import nachbau; sys.exit(nachbau.main(*sys.argv[2:]))",
               dir, root, here + strlen(root) + 1, dir, (char *)0);
        static const char miss[] = "Einbauen ging nicht: python3 fehlt\n";
        _exit(write(1, miss, sizeof miss - 1) < 0 ? 126 : 127);
    }
    close(fd[1]);
    from_child = fd[0];
    fcntl(from_child, F_SETFL, O_NONBLOCK);
    return 1;
}
int learn_poll(char *text, int max) {
    static char line[300];
    static int n;
    char c;
    if (!child) return 0;
    ssize_t got;
    while ((got = read(from_child, &c, 1)) == 1) {
        if (c == '\n') { line[n] = 0; n = 0; snprintf(text, max, "%s", line); } else if (n < (int)sizeof line - 1) line[n++] = c;
    }
    if (got < 0 && errno == EAGAIN) return 1;
    close(from_child); from_child = -1;
    waitpid(child, 0, 0);
    child = 0;
    return 0;
}
void learn_stop(void) {
    if (!child) return;
    kill(-child, SIGTERM); kill(child, SIGTERM);
    waitpid(child, 0, 0);
    close(from_child);
    from_child = -1; child = 0;
}
int learn_load(void) {
    char p[1400], bad[1410];
    if (mods_hash) return 0;
    folders();
    snprintf(p, sizeof p, "%s/teil.so", here);
    if (access(p, R_OK)) return 0;
    void *so = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    const Chunk *c = so ? dlsym(so, "chunks") : 0;
    const Entry *e = so ? dlsym(so, "entries") : 0;
    const int *nc = so ? dlsym(so, "n_chunks") : 0, *ne = so ? dlsym(so, "n_entries") : 0;
    if (c && e && nc && ne && recomp_add(c, *nc, e, *ne)) { recomp_init(); return 1; }
    fprintf(stderr, "Gelerntes %s nicht ladbar: %s\n", p, so ? "unvollstaendig" : dlerror());
    snprintf(bad, sizeof bad, "%s.kaputt", p);
    rename(p, bad);
    return 0;
}
void learn_begin(void) {
    char dir[1100];
    if (mods_hash) return;
    folders();
    snprintf(dir, sizeof dir, "%s/neu", root); mkdir(dir, 0755);
    snprintf(session, sizeof session, "%s/%lld-%d.txt", dir, (long long)time(0), (int)getpid());
    trace_most = 8 << 20;
    trace_start();
}
void learn_save(void) {
    if (!*session || !trace_count) return;
    if (!trace_save(session)) fprintf(stderr, "Gelerntes: %s nicht schreibbar\n", session);
}
void learn_tick(void) {                      /* falls das Programm abstuerzt, ist hoechstens eine Minute verloren */
    static int n;
    if (!*session || ++n % 3000 || trace_count == saved_count) return;
    saved_count = trace_count;
    trace_save(session);
}
#endif

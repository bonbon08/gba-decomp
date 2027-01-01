#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "film.h"
#include "mods.h"
#include "platform.h"
#include "record.h"
#include "video.h"

/* -- hinaus und herein -------------------------------------------------- */
static const char *copy(const char *from, const char *to) {
    static char part[1400];
    static u8 buf[1 << 15];
    size_t n;
    FILE *a = fopen(from, "rb"), *b;
    if (!a) return "Datei nicht lesbar";
    snprintf(part, sizeof part, "%s.neu", to);
    int ok = (b = fopen(part, "wb")) != 0;
    while (ok && (n = fread(buf, 1, sizeof buf, a))) ok = fwrite(buf, 1, n, b) == n;
    if (ferror(a)) ok = 0;
    fclose(a);
    if (b && fclose(b)) ok = 0;
    if (ok && !file_replace(part, to)) return 0;
    remove(part);
    return "Datei nicht schreibbar, vielleicht ist kein Platz mehr";
}
/* Datum am Ende des Namens, "-20261231-194500"; auch mit _02 oder (1) dahinter */
static int date_in(const char *path, char *out) {
    const char *s = strrchr(path, '/');
    int day, at, n;
    for (s = s ? s + 1 : path; *s; s++) if (sscanf(s, "%8d-%6d%n", &day, &at, &n) == 2 && n == 15 && day > 19700000) { snprintf(out, 20, "%.15s", s); return 1; }
    return 0;
}
static int target(const char *rec, const char *end, char *out, int max) {   /* im Ordner fuer Downloads, auf dem RG350M auf der Karte */
    char dir[900], name[60], when[20];
    export_folder(dir, sizeof dir); short_name(name, sizeof name);
    if (!date_in(rec, when)) { time_t t = time(0); strftime(when, sizeof when, "%Y%m%d-%H%M%S", localtime(&t)); }
    for (int i = 0; i < 99; i++) {
        snprintf(out, max, i ? "%s/%s_%s_%02d%s" : "%s/%s_%s%.0d%s", dir, name, when, i, end);
        if (access(out, F_OK)) return 1;
    }
    return 0;
}
static void tail(const char *path, char *name, int max) {                    /* Ordner und Datei, das Ende zaehlt */
    const char *s = strrchr(path, '/');
    while (s && s > path && s[-1] != '/') s--;
    snprintf(name, max, "%s", s ? s : path);
}
const char *rec_export(const char *rec, char *name, int max) {
    char to[1200];
    if (!target(rec, ".aufnahme", to, sizeof to)) return "Zu viele Dateien mit diesem Namen";
    tail(to, name, max);
    return copy(rec, to);
}
const char *rec_import(const char *path) {
    char base[1100], when[20], to[1200];
    const char *err = play_start(path);              /* passt sie zu diesem Spiel? */
    play_stop();
    if (err) return err;
    if (!rec_folder(base, sizeof base)) return "Kein Ordner zum Schreiben";
    if (!date_in(path, when)) { time_t t = time(0); strftime(when, sizeof when, "%Y%m%d-%H%M%S", localtime(&t)); }
    for (int i = 0; i < 99; i++) {
        snprintf(to, sizeof to, i ? "%s-%s-%02d.aufnahme" : "%s-%s%.0d.aufnahme", base, when, i);
        if (access(to, F_OK)) return copy(path, to);
    }
    return "Zu viele Aufzeichnungen mit diesem Datum";
}

#if defined(HANDHELD) || defined(__SWITCH__)        /* dort gibt es kein ffmpeg */
const char *film_open(const char *path) { (void)path; return "Filme entstehen am PC: Aufzeichnung exportieren und dort umwandeln"; }
int film_frame(u32 done, u32 total) { (void)done; (void)total; return 0; }
int film_sound(const i16 *data, int n) { (void)data; (void)n; return 0; }
const char *film_close(int ok) { (void)ok; return 0; }
int film_start(const char *rec, char *name, int max) { (void)rec; (void)name; (void)max; return 0; }
int film_poll(char *text, int max) { (void)text; (void)max; return 0; }
int film_busy(void) { return 0; }
void film_stop(void) {}
#else
#include <sys/wait.h>
/* -- der Film ----------------------------------------------------------- */
static char out_path[1200], picture[1300], sound[1300];
static pid_t packer;
static FILE *pipe_to, *raw;
static int width, height;
static pid_t run(char *const argv[], int in) {
    pid_t p = fork();
    if (p) return p;
    if (in >= 0) dup2(in, 0); else { int n = open("/dev/null", O_RDONLY); if (n >= 0) dup2(n, 0); }
    dup2(2, 1);                                      /* Meldungen von ffmpeg nicht unter den Fortschritt mischen */
    execvp(argv[0], argv);
    _exit(127);
}
static int done_well(pid_t p) { int s; return p > 0 && waitpid(p, &s, 0) == p && WIFEXITED(s) && !WEXITSTATUS(s); }
const char *film_open(const char *path) {
    snprintf(out_path, sizeof out_path, "%s", path);
    snprintf(picture, sizeof picture, "%s.bild.mp4", path); snprintf(sound, sizeof sound, "%s.ton", path);
    signal(SIGPIPE, SIG_IGN);
    char *ask[] = {"ffmpeg", "-loglevel", "error", "-version", 0};
    int quiet = open("/dev/null", O_WRONLY), err = dup(2);
    if (quiet >= 0) dup2(quiet, 2);
    int have = done_well(run(ask, -1));
    dup2(err, 2); close(err); if (quiet >= 0) close(quiet);
    if (!have) return "ffmpeg fehlt, bitte installieren";
    return (raw = fopen(sound, "wb")) ? 0 : "Datei nicht schreibbar";
}
int film_frame(u32 done, u32 total) {
    static int told = -1;
    u32 *px;
    int w, h, now = total ? (u64)done * 100 / total : 0;
    video_image(&px, &w, &h);
    if (!pipe_to) {
        char size[40], rate[40];
        int fd[2];
        snprintf(size, sizeof size, "%dx%d", width = SCREEN_W * hd, height = SCREEN_H * hd); snprintf(rate, sizeof rate, "%d/%d", CLOCK, FRAME_CYCLES);
        char *cmd[] = {"ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "bgr0", "-video_size", size, "-framerate", rate, "-i", "-",
                       "-c:v", "libx264", "-preset", "veryfast", "-crf", "17", "-pix_fmt", "yuv420p", picture, 0};
        if (pipe2(fd, O_CLOEXEC)) return 0;
        packer = run(cmd, fd[0]);
        close(fd[0]);
        if (packer < 0 || !(pipe_to = fdopen(fd[1], "wb"))) { close(fd[1]); return 0; }
    }
    if (now != told) { printf("Film %d %%\n", told = now); fflush(stdout); }
    if (w == width && h == height) return fwrite(px, (size_t)w * h * 4, 1, pipe_to) == 1;
    static u32 line[SCREEN_W * MAX_HD];              /* das allererste Bild ist noch nicht vergroessert */
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) line[x] = px[y * h / height * w + x * w / width];
        if (fwrite(line, 4, width, pipe_to) != (size_t)width) return 0;
    }
    return 1;
}
int film_sound(const i16 *data, int n) { return fwrite(data, 4, n, raw) == (size_t)n; }
const char *film_close(int ok) {
    char part[1300], rate[20];
    if (pipe_to && fclose(pipe_to)) ok = 0;
    if (!pipe_to || !done_well(packer)) ok = 0;
    if (raw && fclose(raw)) ok = 0;
    pipe_to = raw = 0;
    snprintf(part, sizeof part, "%s.neu.mp4", out_path); snprintf(rate, sizeof rate, "%d", RATE);
    char *cmd[] = {"ffmpeg", "-y", "-loglevel", "error", "-i", picture, "-f", "s16le", "-ar", rate, "-ac", "2", "-i", sound,
                   "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-ar", "48000", "-movflags", "+faststart", part, 0};
    if (ok) ok = done_well(run(cmd, -1)) && !file_replace(part, out_path);
    remove(picture); remove(sound); remove(part);
    return ok ? 0 : "Film ging nicht: ffmpeg meldet einen Fehler oder die Platte ist voll";
}

/* -- im Hintergrund, vom Menue aus -------------------------------------- */
static pid_t child;
static int from_child = -1;
static char made[200], made_path[1200];
extern char **self_args;
int film_start(const char *rec, char *name, int max) {
    char hd_[12], aa[12];
    char *argv[80];
    int n = 0, fd[2];
    if (child || !target(rec, ".mp4", made_path, sizeof made_path)) return 0;
    tail(made_path, made, sizeof made); snprintf(name, max, "%s", made);
    for (char **a = self_args; *a && n < 60; a++) {                            /* Modul, Profil und Grafikpaket wie hier */
        if (!strcmp(*a, "--capture") && a[1]) a++;                             /* sonst wuerde die laufende Aufzeichnung ueberschrieben */
        else argv[n++] = *a;
    }
    snprintf(hd_, sizeof hd_, "%d", hd < 4 ? 4 : hd); snprintf(aa, sizeof aa, "%d", smooth);
    char *more[] = {"--replay", (char *)rec, "--film", made_path, "--hd", hd_, "--aa", aa, lcd ? "--lcd" : 0, blend ? "--blend" : 0, raster ? "--raster" : 0};
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) if (more[i]) argv[n++] = more[i];
    argv[n] = 0;
    if (pipe2(fd, O_CLOEXEC)) return 0;
    if (!(child = fork())) {
        setpgid(0, 0);
        dup2(fd[1], 1);
        execv("/proc/self/exe", argv);
        _exit(127);
    }
    close(fd[1]);
    if (child < 0) { child = 0; close(fd[0]); return 0; }
    from_child = fd[0];
    fcntl(from_child, F_SETFL, O_NONBLOCK);
    return 1;
}
int film_busy(void) { return child != 0; }
int film_poll(char *text, int max) {
    static char line[100];
    static int n;
    char c;
    int fresh = 0, percent, status = 0;
    ssize_t got;
    if (!child) return 0;
    while ((got = read(from_child, &c, 1)) == 1) {
        if (c != '\n') { if (n < (int)sizeof line - 1) line[n++] = c; continue; }
        line[n] = 0; n = 0;
        if (sscanf(line, "Film %d", &percent) == 1) { snprintf(text, max, "Film entsteht: %d %%", percent); fresh = 1; }
    }
    if (got < 0 && (errno == EAGAIN || errno == EINTR)) return fresh;
    close(from_child); from_child = -1;
    waitpid(child, &status, 0);
    child = 0;
    if (WIFEXITED(status) && !WEXITSTATUS(status)) snprintf(text, max, "Film fertig: %s", made);
    else snprintf(text, max, "Film ging nicht. Ist ffmpeg installiert und noch Platz auf der Platte?");
    return 1;
}
void film_stop(void) {
    char p[1300];
    static const char *const left[] = {".bild.mp4", ".ton", ".neu.mp4"};
    if (!child) return;
    kill(-child, SIGTERM);
    waitpid(child, 0, 0);
    close(from_child);
    from_child = -1; child = 0;
    for (int i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s%s", made_path, left[i]); remove(p); }
}
#endif

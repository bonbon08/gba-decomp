/* Aufzeichnung der Bewegungen, siehe record.h
 *
 * Datei: "SPIELAUF", u32 Fassung, u32 Eingabebytes je Bild, u64 Spiel, u64 Programmfassung, danach Befehle:
 *   1 n                Zahl        n Bilder mit unveraenderten Eingaben
 *   2 k (stelle wert)  k Paare     geaenderte Eingabebytes
 *   3 summe            u64         Pruefsumme des Speichers an dieser Stelle
 *   4 roh gepackt summe ...        Zustand mit Pruefsumme der gepackten Bytes, ein beschaedigter koennte alles aufhaengen; danach zaehlen alle Eingaben wieder ab 0
 * Zahlen stehen mit 7 Bit je Byte, das oberste Bit heisst: es geht weiter. Ein abgeschnittenes Ende (Absturz, Akku leer) stoert nicht. */
#include <dirent.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "record.h"

enum { OP_RUN = 1, OP_CHANGE, OP_SUM, OP_STATE };
enum { VERSION = 1, SUM_EVERY = 512, FLUSH_EVERY = 256, HEAD = 32, MOST = 64 << 20 };
static const char MAGIC[8] = {'S', 'P', 'I', 'E', 'L', 'A', 'U', 'F'};

/* -- Packen ------------------------------------------------------------- */
/* Folge von: Zahl der Zeichen, Zeichen, Laenge der Wiederholung, Abstand */
static u8 *num(u8 *o, u32 v) { while (v > 127) *o++ = v | 128, v >>= 7; *o++ = v; return o; }
static int get_num(const u8 *d, size_t n, size_t *at, u32 *v) {
    *v = 0;
    for (int s = 0; s < 35 && *at < n; s += 7) { u8 b = d[(*at)++]; *v |= (u32)(b & 127) << s; if (!(b & 128)) return 1; }
    return 0;
}
static u32 four(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u8 *lz_pack(const u8 *s, size_t n, size_t *size) {
    enum { BITS = 15, LEAST = 8 };
    static u32 seen[1 << BITS];              /* Stelle + 1 */
    u8 *out = malloc(n + n / 64 + 64), *o = out;
    size_t at = 0, from = 0;
    if (!out) return 0;
    memset(seen, 0, sizeof seen);
    while (at + LEAST <= n) {
        u32 h = four(s + at) * 2654435761u >> (32 - BITS), was = seen[h];
        size_t len = 0;
        seen[h] = at + 1;
        if (was--) while (at + len < n && s[was + len] == s[at + len]) len++;
        if (len < LEAST) { at++; continue; }
        o = num(o, at - from); memcpy(o, s + from, at - from); o += at - from;
        o = num(num(o, len), at - was);
        at += len; from = at;
    }
    o = num(o, n - from); memcpy(o, s + from, n - from); o += n - from;
    *size = o - out;
    return out;
}
static u8 *lz_unpack(const u8 *d, size_t n, size_t size) {
    u8 *out = malloc(size ? size : 1);
    size_t at = 0, to = 0;
    u32 v, back;
    while (out && to < size) {
        if (!get_num(d, n, &at, &v) || v > n - at || v > size - to) break;
        memcpy(out + to, d + at, v); at += v; to += v;
        if (to == size) return out;
        if (!get_num(d, n, &at, &v) || !get_num(d, n, &at, &back) || !v || v > size - to || !back || back > to) break;
        for (; v--; to++) out[to] = out[to - back];
    }
    if (out && to == size) return out;
    free(out);
    return 0;
}
u64 rec_sum(const void *p, size_t n, u64 h) {
    const u8 *b = p;
    u32 x = h, y = h >> 32;
    for (; n >= 4; b += 4, n -= 4) { x = (x ^ four(b)) * 2654435761u; x ^= x >> 15; y = y * 31 + x; }
    while (n--) x = (x ^ *b++) * 2654435761u, y = y * 31 + x;
    return (u64)y << 32 | x;
}

/* -- Aufzeichnen -------------------------------------------------------- */
int rec_auto;
static FILE *file;
static char file_path[1300];
static u8 now[REC_INPUT];                    /* zuletzt geschriebene oder gesetzte Eingaben */
static int width;
static u32 run, since, count;                /* noch nicht geschriebene Bilder; seit dem letzten Zustand; alle */

static void out_run(void) {
    u8 b[8], *o = b;
    if (!run) return;
    *o++ = OP_RUN; o = num(o, run);
    fwrite(b, 1, o - b, file);
    run = 0;
}
static void give_up(void) { fprintf(stderr, "Aufzeichnung: %s nicht schreibbar\n", file_path); fclose(file); file = 0; }
void rec_mark(void) {
    u8 *raw, *small, b[16], *o = b;
    size_t n, k;
    if (!file) return;
    out_run();
    if (!rec_pack(&raw, &n)) return;
    if ((small = lz_pack(raw, n, &k))) {
        *o++ = OP_STATE; o = num(num(o, n), k);
        u64 h = rec_sum(small, k, 1);
        fwrite(b, 1, o - b, file); fwrite(&h, 8, 1, file); fwrite(small, 1, k, file);
        rec_unpack(raw, n, 0);               /* damit auch alles gleich ist, was nicht im Zustand steht */
    }
    free(small); free(raw);
    memset(now, 0, sizeof now);
    since = 0;
    if (fflush(file) || !small) give_up();
}
const char *rec_start(const char *path) {
    u8 h[HEAD];
    rec_stop(); play_stop();
    if (path) snprintf(file_path, sizeof file_path, "%s", path);
    else {
        char base[1200], day[40];
        time_t t = time(0);
        if (!rec_folder(base, sizeof base)) return "Kein Ordner zum Schreiben";
        strftime(day, sizeof day, "%Y%m%d-%H%M%S", localtime(&t));
        for (int i = 0; i < 99; i++) {
            snprintf(file_path, sizeof file_path, i ? "%s-%s-%02d.aufnahme" : "%s-%s.aufnahme", base, day, i);
            if (access(file_path, F_OK)) break;
        }
    }
    if (!(file = fopen(file_path, "wb"))) return "Datei nicht schreibbar";
    u32 v[2] = {VERSION, width = rec_input_get(now)};
    u64 id[2] = {rec_game(), rec_build()};
    memcpy(h, MAGIC, 8); memcpy(h + 8, v, 8); memcpy(h + 16, id, 16);
    fwrite(h, 1, HEAD, file);
    run = count = 0;
    rec_mark();
    return file ? 0 : "Datei nicht schreibbar";
}
int rec_on(void) { return file != 0; }
int rec_stop(void) {
    if (!file) return 0;
    out_run();
    if (fclose(file)) fprintf(stderr, "Aufzeichnung: %s unvollstaendig\n", file_path);
    file = 0;
    if (count < rec_rate * 2) { remove(file_path); return 0; }
    return count;
}
static void note(void) {
    u8 v[REC_INPUT], b[REC_INPUT * 2 + 4];
    int n = 0;
    if (since && since % SUM_EVERY == 0) { u64 h = rec_hash(); out_run(); fputc(OP_SUM, file); fwrite(&h, 8, 1, file); }
    rec_input_get(v);
    for (int i = 0; i < width; i++) if (v[i] != now[i]) b[2 + n * 2] = i, b[3 + n++ * 2] = now[i] = v[i];
    if (n) { out_run(); b[0] = OP_CHANGE; b[1] = n; fwrite(b, 1, 2 + n * 2, file); }
    run++; since++; count++;
    if (count % FLUSH_EVERY == 0) { out_run(); if (fflush(file)) give_up(); }
}

/* -- Abspielen ---------------------------------------------------------- */
static u8 *tape;
static size_t tape_n, tape_at;
static u32 left, played, length, differs;
static int rolling;                          /* 1: laeuft, 2: zu Ende */
static char result[160];

/* einen Befehl ausfuehren oder nur pruefen; 0: Ende oder unverstaendlich */
static int step(int act, u32 *frames) {
    size_t at = tape_at;
    u32 v, k;
    *frames = 0;
    if (at >= tape_n) return 0;
    switch (tape[at++]) {
    case OP_RUN:
        if (!get_num(tape, tape_n, &at, &v)) return 0;
        *frames = v;
        break;
    case OP_CHANGE:
        if (at >= tape_n || !(v = tape[at++]) || v * 2 > tape_n - at) return 0;
        for (; v--; at += 2) { if (tape[at] >= width) return 0; if (act) now[tape[at]] = tape[at + 1]; }
        break;
    case OP_SUM: {
        u64 h;
        if (tape_n - at < 8) return 0;
        memcpy(&h, tape + at, 8);
        if (act && !differs && h != rec_hash()) differs = played ? played : 1;
        at += 8;
        break; }
    case OP_STATE: {
        u64 h;
        if (!get_num(tape, tape_n, &at, &v) || !get_num(tape, tape_n, &at, &k) || v > MOST || tape_n - at < 8 || k > tape_n - at - 8) return 0;
        memcpy(&h, tape + at, 8); at += 8;
        if (!act && h != rec_sum(tape + at, k, 1)) return 0;
        if (act) {
            u8 *raw = lz_unpack(tape + at, k, v);
            int ok = raw && rec_unpack(raw, v, 1);
            free(raw);
            if (!ok) return 0;
            memset(now, 0, sizeof now);
        }
        at += k;
        break; }
    default: return 0;
    }
    tape_at = at;
    return 1;
}
static const char *load(const char *path, u64 id[2]) {
    u32 v[2], n;
    struct stat st;
    FILE *f = fopen(path, "rb");
    play_stop();
    if (!f) return "Datei nicht lesbar";
    if (fstat(fileno(f), &st) || st.st_size < HEAD || st.st_size > MOST * 4ll || !(tape = malloc(st.st_size))) { fclose(f); return "Keine Aufzeichnung"; }
    tape_n = fread(tape, 1, st.st_size, f);
    fclose(f);
    const char *err = 0;
    if (tape_n < HEAD || memcmp(tape, MAGIC, 8)) err = "Keine Aufzeichnung";
    else {
        memcpy(v, tape + 8, 8); memcpy(id, tape + 16, 16);
        if (id[0] != rec_game()) err = "Gehört zu einem anderen Spiel";
        else if (v[0] != VERSION || v[1] < 1 || v[1] > REC_INPUT) err = "Aus einer anderen Programmfassung";
        else width = v[1];
    }
    if (err) { free(tape); tape = 0; return err; }
    tape_at = HEAD; length = 0;
    if (tape_at < tape_n && tape[tape_at] == OP_STATE) while (step(0, &n)) length += n;
    tape_n = tape_at;                        /* was dahinter kommt, ist abgeschnitten */
    tape_at = HEAD;
    if (!length) { free(tape); tape = 0; return "Die Aufzeichnung ist leer"; }
    return 0;
}
static int other_build;
const char *play_start(const char *path) {
    u64 id[2];
    u32 n;
    u8 v[REC_INPUT];
    rec_stop();
    const char *err = load(path, id);
    if (err) return err;
    left = played = differs = 0;
    other_build = id[1] != rec_build();
    if (width != rec_input_get(v) || !step(1, &n)) { play_stop(); return "Aus einer anderen Programmfassung"; }
    rolling = 1;
    return 0;
}
int play_on(void) { return rolling; }
void play_stop(void) { free(tape); tape = 0; rolling = 0; }
int play_differs(void) { return differs; }
const char *play_result(void) {
    char at[20];
    rec_clock(differs, at, sizeof at);
    if (played < length) snprintf(result, sizeof result, "Wiedergabe abgebrochen");
    else if (!differs) snprintf(result, sizeof result, "Wiedergabe zu Ende");
    else snprintf(result, sizeof result, other_build ? "Wiedergabe zu Ende, ab %s abgewichen (andere Programmfassung)" : "Wiedergabe zu Ende, ab %s abgewichen", at);
    return result;
}
int rec_frame(void) {
    if (file) note();
    if (!rolling) return 1;
    while (!left) if (rolling > 1 || !step(1, &left)) { rolling = 2; return 0; }        /* bleibt so bis play_stop */
    left--; played++;
    rec_input_set(now);
    return 1;
}
u32 rec_now(void) { return file ? count : played; }
u32 rec_total(void) { return file ? count : length; }
void rec_clock(u32 frames, char *out, int max) { int s = frames / rec_rate; snprintf(out, max, "%d:%02d", s / 60, s % 60); }

/* -- Uebersicht --------------------------------------------------------- */
static int newer(const void *a, const void *b) { return strcmp(((const RecFile *)b)->path, ((const RecFile *)a)->path); }
int rec_list(RecFile *out, int max) {
    char dir[1200], *base;
    int n = 0;
    if (file || rolling || !rec_folder(dir, sizeof dir) || !(base = strrchr(dir, '/'))) return 0;
    *base++ = 0;
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t k = strlen(e->d_name), b = strlen(base);
        if (k < b + 25 || k > 200 || strncmp(e->d_name, base, b) || strcmp(e->d_name + k - 9, ".aufnahme")) continue;
        RecFile r = {.frames = 0};
        int y, mo, day, h, mi;
        snprintf(r.path, sizeof r.path, "%.1000s/%.250s", dir, e->d_name);
        if (sscanf(e->d_name + b, "-%4d%2d%2d-%2d%2d", &y, &mo, &day, &h, &mi) != 5) continue;
        snprintf(r.when, sizeof r.when, "%02d.%02d.%02d %02d:%02d", day, mo, y % 100, h, mi);
        if (!max) { closedir(d); return 1; }
        if (n < max) out[n++] = r;
        else { qsort(out, n, sizeof *out, newer); if (newer(&out[n - 1], &r) > 0) out[n - 1] = r; }     /* aelteste faellt weg */
    }
    if (d) closedir(d);
    qsort(out, n, sizeof *out, newer);
    for (int i = 0; i < n; i++) { u64 id[2]; if (!load(out[i].path, id)) out[i].frames = length; play_stop(); }
    return n;
}

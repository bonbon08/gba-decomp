/* Eingabeskript: "BILD a right" haelt diese Knoepfe bis zur naechsten Zeile, "BILD" laesst los, "BILD tap start" tippt kurz */
#include <stdlib.h>
#include "gba.h"
static const char *const names[10] = {"a", "b", "select", "start", "right", "left", "up", "down", "r", "l"};
typedef struct { u32 frame; u16 keys; } Line;
static Line *lines;
static int n_lines, at;
u32 script_last;
static void add(u32 frame, u16 keys) {
    if (!(n_lines & 255)) lines = realloc(lines, (n_lines + 256) * sizeof *lines);
    int i = n_lines++;
    while (i > 0 && lines[i - 1].frame > frame) { lines[i] = lines[i - 1]; i--; }
    lines[i] = (Line){frame, keys};
    if (frame > script_last) script_last = frame;
}
int script_load(const char *path) {
    FILE *f = res_open(path, "r");
    if (!f) return 0;
    char row[256];
    while (fgets(row, sizeof row, f)) {
        char *p, *w;
        u32 n = strtoul(row, &p, 10);
        if (p == row) continue;
        p[strcspn(p, "#\r\n")] = 0;
        u16 keys = 0;
        int tap = 0;
        for (w = strtok(p, " +\t"); w; w = strtok(0, " +\t")) {
            if (!strcmp(w, "tap")) tap = 1;
            int i = 0;
            while (i < 10 && strcmp(w, names[i])) i++;
            if (i < 10) keys |= 1 << i; else if (strcmp(w, "tap")) fprintf(stderr, "%s: unbekannte Taste %s\n", path, w);
        }
        add(n, keys);
        if (tap) add(n + 4, 0);
    }
    fclose(f);
    return 1;
}
void script_step(u32 frame) {
    while (at > 0 && lines[at - 1].frame > frame) at--;
    for (; at < n_lines && lines[at].frame <= frame; at++) m.keys = lines[at].keys;
}
static FILE *rec;
int script_record(const char *path) { return (rec = fopen(path, "w")) != 0; }
static void put(u32 frame, u16 keys) {
    fprintf(rec, "%u", frame);
    for (int i = 0; i < 10; i++) if (keys >> i & 1) fprintf(rec, " %s", names[i]);
    fputc('\n', rec);
}
void script_note(u32 frame) {
    static u16 was;
    if (rec && was != m.keys) { put(frame, m.keys); was = m.keys; fflush(rec); }
}
void script_end(u32 frame) { if (rec) { put(frame, 0); fclose(rec); rec = 0; } }

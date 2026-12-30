/* Eingabeskript: "BILD a right" haelt diese Knoepfe bis zur naechsten Zeile, "BILD" laesst los, "BILD tap start" tippt kurz,
 * "BILD poke ADRESSE BYTES" schreibt in den Arbeitsspeicher */
#include <stdlib.h>
#include "cpu.h"
#include "recomp.h"
static const char *const names[10] = {"a", "b", "select", "start", "right", "left", "up", "down", "r", "l"};
typedef struct { u32 frame; u16 keys; int poke; u32 to; u8 byte; } Line;
static Line *lines;
static int n_lines, at;
u32 script_last, script_to;
int key_number(const char *name) { for (int i = 0; i < 10; i++) if (!strcmp(name, names[i])) return i; return -1; }
static void add(u32 frame, u16 keys, int poke, u32 to, u8 byte) {
    if (!(n_lines & 255)) lines = realloc(lines, (n_lines + 256) * sizeof *lines);
    int i = n_lines++;
    while (i > 0 && lines[i - 1].frame > frame) { lines[i] = lines[i - 1]; i--; }
    lines[i] = (Line){frame, keys, poke, to, byte};
    if (frame > script_last) script_last = frame;
}
int script_load(const char *path) {
    FILE *f = res_open(path, "r");
    if (!f) return 0;
    char row[256];
    int tail;
    while (fgets(row, sizeof row, f)) {
        char *p, *w;
        u32 n = strtoul(row, &p, 10);
        if (p == row) continue;
        p[strcspn(p, "#\r\n")] = 0;
        unsigned to, byte;
        if (sscanf(p, " poke %x %n", &to, (tail = 0, &tail)) == 1 && tail) {
            for (char *h = p + tail; sscanf(h, "%2x", &byte) == 1 && ram_at(to, 1); h += 2) add(n, 0, 1, to++, byte);
            continue;
        }
        u16 keys = 0;
        int tap = 0, mark = 0;
        for (w = strtok(p, " +\t"); w; w = strtok(0, " +\t")) {
            int i = key_number(w);
            if (!strcmp(w, "tap")) tap = 1;
            else if (!strcmp(w, "end")) script_to = n, mark = 1;
            else if (!strcmp(w, "begin")) mark = 1;            /* Anfang der Vorfuehrung, wertet port.py aus */
            else if (i >= 0) keys |= 1 << i; else fprintf(stderr, "%s: unbekannte Taste %s\n", path, w);
        }
        if (mark) continue;
        add(n, keys, 0, 0, 0);
        if (tap) add(n + 4, 0, 0, 0, 0);
    }
    fclose(f);
    return 1;
}
void script_step(u32 frame) {
    while (at > 0 && lines[at - 1].frame > frame) at--;
    for (; at < n_lines && lines[at].frame <= frame; at++) {
        const Line *l = &lines[at];
        if (l->poke) { *ram_at(l->to, 1) = l->byte; code_written(l->to & ~1u, 2); } else m.keys = l->keys;
    }
}
static FILE *rec;
int recording(void) { return rec != 0; }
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

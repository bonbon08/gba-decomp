/* Leistungsanzeige, siehe perf.h. Kostet ausgeschaltet nichts als eine Abfrage */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "perf.h"
#include "depth.h"
#include "cube.h"
#include "record.h"
int perf;
const char *const perf_names[3] = {"Aus", "Bilder je Sekunde", "Ausführlich"};
static u64 last, begun, spent[PERF_N], worst, busy, was_interpreted;
static u32 was_frame, frames, drawn;
static char line[3][120];
static int lines;
/* Auf dem Handgeraet rechnen Spiel und Ausgabe nebeneinander: dort zaehlt nur, was der Faden selbst rechnet, nicht sein Warten */
u64 perf_now(void) {
#ifdef HANDHELD
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (t.tv_sec * 1000000000ull + t.tv_nsec) / 1000 * (SDL_GetPerformanceFrequency() / 1000) / 1000;
#else
    return SDL_GetPerformanceCounter();
#endif
}
void perf_add(int what, u64 time) { if (perf) { spent[what] += time; busy += time; } }
void perf_lap(int what) {
    if (!perf) { last = 0; return; }
    u64 t = perf_now();
    if (last) { spent[what] += t - last; if (what != PERF_WAIT) busy += t - last; }
    last = t;
}
void perf_loop(u32 frame, int shown, u64 interpreted) {
    if (!perf) { begun = 0; lines = 0; return; }
    u64 t = SDL_GetPerformanceCounter(), f = SDL_GetPerformanceFrequency();
    if (!begun) { begun = t; was_frame = frame; was_interpreted = interpreted; frames = drawn = 0; busy = worst = 0; for (int i = 0; i < PERF_N; i++) spent[i] = 0; return; }
    u32 moved = frame - was_frame;           /* nach Neustart oder geladenem Stand springt die Bildnummer */
    was_frame = frame;
    if (moved < 1000) frames += moved;
    drawn += shown;
    if (busy > worst) worst = busy;
    busy = 0;
    if (t - begun < f / 2) return;
    double s = (double)(t - begun) / f, ms = 1000.0 / f, one = frames ? frames : 1, pic = drawn ? drawn : 1;
    /* Der Bildwechsel wartet auf den Bildschirm und, wenn der nicht mitkommt, auf den Grafikchip. Laeuft alles in vollem Tempo, ist es nur der Bildschirm und keine Last */
    if (drawn < frames * .94 || frames / s < rec_rate * .94) spent[PERF_OUTPUT] += spent[PERF_SHOW];
    double all = spent[PERF_GAME] + spent[PERF_PICTURE] + spent[PERF_OUTPUT];
    snprintf(line[0], sizeof *line, "%.1f FPS · Tempo %.0f %%", drawn / s, frames / s / rec_rate * 100);
    if ((depth || cube) && depth_rows) snprintf(line[0] + strlen(line[0]), sizeof *line - strlen(line[0]), " · %s mit %d Zeilen", cube ? "3D" : "2.5D", depth_rows);
    snprintf(line[1], sizeof *line, "Spiel %.1f · Bild %.1f · Ausgabe %.1f ms", spent[PERF_GAME] * ms / one, spent[PERF_PICTURE] * ms / pic, spent[PERF_OUTPUT] * ms / pic);
    snprintf(line[2], sizeof *line, "Last %.0f %% · längstes %.1f ms · Interpreter %.0f/Bild", all / (t - begun) * 100, worst * ms, (interpreted - was_interpreted) / one);
    lines = 3;
    begun = t; frames = drawn = 0; worst = 0; was_interpreted = interpreted;      /* ohne Luecke weiterzaehlen */
    for (int i = 0; i < PERF_N; i++) spent[i] = 0;
#ifdef __SWITCH__
    static int again;
    if (again++ % 20 == 0)                   /* alle zehn Sekunden in meldungen.txt */
#else
    if (getenv("PERF_LOG"))
#endif
        fprintf(stderr, "%s · %s · %s\n", line[0], line[1], line[2]);     /* zum Messen auf dem Geraet */
}
void perf_draw(SDL_Renderer *r, const char *more) {
    int w, h, n = !lines ? 0 : perf > 1 ? 3 : 1, cols = 0;
    if (!perf || !(n || more)) return;
    SDL_GetRendererOutputSize(r, &w, &h);
    float k = h / 32.0f / FONT_H, cw = FONT_W * k, rh = FONT_H * k;
    for (int i = 0; i < n; i++) if (ui_columns(line[i]) > cols) cols = ui_columns(line[i]);
    if (more && ui_columns(more) > cols) cols = ui_columns(more);
    if ((cols + 1) * cw > w) k *= w / ((cols + 1) * cw), cw = FONT_W * k, rh = FONT_H * k;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 16, 16, 24, 190);
    SDL_FRect box = {0, 0, (cols + 1) * cw, (n + !!more + 0.4f) * rh};
    SDL_RenderFillRectF(r, &box);
    for (int i = 0; i < n; i++) ui_text(r, cw / 2, (i + 0.2f) * rh, k, i ? 0xC8D0DC : 0x80E080, line[i]);
    if (more) ui_text(r, cw / 2, (n + 0.2f) * rh, k, 0xFFC060, more);
}

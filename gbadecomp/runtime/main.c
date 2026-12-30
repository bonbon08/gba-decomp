/* Startprogramm: mit Fenster oder ohne zum Messen und Pruefen */
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "recomp.h"
#include "video.h"
int window_main(const char *title);
void settings_load(void);

FILE *res_open(const char *path, const char *mode) {
    if (strncmp(path, "@/", 2)) return fopen(path, mode);
    for (const Embedded *e = embedded; e->name; e++) if (!strcmp(e->name, path)) return fmemopen((void *)e->data, e->end - e->data, "rb");
    return 0;
}
const char *data_dir(void) {
    static char dir[1000];
    if (dir[0]) return dir;
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x) snprintf(dir, sizeof dir, "%s", x);
    else if (h) snprintf(dir, sizeof dir, "%s/.local/share", h);
    else return 0;
    strncat(dir, "/gbadecomp", sizeof dir - strlen(dir) - 1);
    for (char *p = dir + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    if (mkdir(dir, 0755) && errno != EEXIST) { dir[0] = 0; return 0; }
    return dir;
}
static void shot(const char *dir, u32 n) {
    char name[1200];
    snprintf(name, sizeof name, "%s/%06u.ppm", dir, n);
    FILE *f = fopen(name, "wb");
    if (!f) { perror(name); return; }
    u32 *p; int w, h;
    video_image(&p, &w, &h);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { u8 c[3] = {p[i] >> 16, p[i] >> 8, p[i]}; fwrite(c, 1, 3, f); }
    fclose(f);
}
static void wav_head(FILE *f, u32 bytes) {
    u32 h[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, RATE, RATE * 4, 4 | 16 << 16, 0x61746164, bytes};
    rewind(f); fwrite(h, 44, 1, f);
}
static u64 hash_all(void) {
    Cpu keep = m.cpu;
    u32 dirty = m.save_dirty;
    m.save_dirty = 0;
    m.cpu.jumped = m.cpu.fall = 0; m.cpu.fs = m.cpu.fj = m.cpu.lit = 0; m.cpu.rom = 0;
    u64 h = fnv(&m, sizeof m, FNV);
    m.cpu = keep; m.save_dirty = dirty;
    return h;
}
/* Zufallsspieler: drueckt vor allem A und Start, damit auch ohne Skript etwas passiert */
static u32 dice;
static u32 roll(u32 n) { dice = dice * 1664525 + 1013904223; return (dice >> 16) % n; }
static void random_keys(u32 frame) {
    static u32 until;
    static const u16 pick[16] = {1, 1, 1, 8, 2, 16, 16, 16, 32, 64, 128, 1 | 16, 2 | 16, 1 | 32, 256, 512};
    if (frame < until) return;
    m.keys = m.keys ? 0 : pick[roll(16)];
    until = frame + (m.keys ? m.keys & 0xF0 ? 10 + roll(50) : 4 + roll(8) : 4 + roll(20));
}

int main(int argc, char **given) {
    int n = 0;
    while (embedded_args[n]) n++;
    char **argv = calloc(argc + n + 1, sizeof *argv);
    argv[0] = given[0];
    for (int i = 0; i < n; i++) argv[1 + i] = (char *)embedded_args[i];     /* eigene Angaben ueberstimmen eingebaute */
    for (int i = 1; i < argc; i++) argv[n + i] = given[i];
    argc += n;
    u32 frames = 0, every = 0, hash_every = 0;
    const char *file = 0, *shots = 0, *learn = 0, *wav = 0, *dump = 0, *from = 0, *to = 0, *sav = 0;
    int random = 0, stats = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames")) frames = 1;
    if (!frames) settings_load();
    for (int i = 1; i < argc; i++) {
#define ARG(x) (!strcmp(argv[i], x) && i + 1 < argc)
        if (ARG("--frames")) frames = atoi(argv[++i]);
        else if (ARG("--shots")) shots = argv[++i];
        else if (ARG("--every")) every = atoi(argv[++i]);
        else if (ARG("--hash")) hash_every = atoi(argv[++i]);
        else if (ARG("--input")) { if (!script_load(argv[++i])) { perror(argv[i]); return 1; } }
        else if (ARG("--random")) { dice = atoi(argv[++i]); random = 1; }
        else if (ARG("--learn")) learn = argv[++i];
        else if (ARG("--wav")) wav = argv[++i];
        else if (ARG("--channels")) channel_mask = strtol(argv[++i], 0, 0);
        else if (ARG("--record")) { if (!script_record(argv[++i])) { perror(argv[i]); return 1; } }
        else if (ARG("--dump")) dump = argv[++i];
        else if (ARG("--load-state")) from = argv[++i];
        else if (ARG("--save-state")) to = argv[++i];
        else if (ARG("--save")) sav = argv[++i];
        else if (ARG("--hd")) hd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--smooth")) smooth = 1;
        else if (!strcmp(argv[i], "--lcd")) lcd = 1;
        else if (!strcmp(argv[i], "--raster")) raster = 1;
        else if (!strcmp(argv[i], "--interp")) use_translated = 0;
        else if (!strcmp(argv[i], "--stats")) stats = 1;
        else if (argv[i][0] == '-') { fprintf(stderr, "Unbekannte oder unvollstaendige Option %s\n", argv[i]); return 2; }
        else file = argv[i];
    }
    if (hd < 1 || hd > MAX_HD) hd = 1;
    if (smooth && hd < 2) hd = 4;
    if (!file) { fprintf(stderr, "Aufruf: %s spiel.gba [Optionen]\n", argv[0]); return 2; }
    if (!rom_load(file)) { fprintf(stderr, "%s: nicht lesbar oder kein GBA-Modul\n", file); return 1; }
    fixed_clock = frames != 0;
    save_detect();
    char path[1200];
    if (sav) save_open(sav);
    else if (!frames && data_dir()) { snprintf(path, sizeof path, "%s/%016llx.sav", data_dir(), (unsigned long long)rom_id()); save_open(path); }
    if (stats) interp_count = calloc(0x1024000, 4);
    recomp_init();
    machine_reset();
    if (learn) trace_start();
    if (from && !state_load(from)) { fprintf(stderr, "Speicherstand %s passt nicht\n", from); return 1; }
    audio_on = !frames || wav;
    if (!frames) {
        char title[13] = "";
        memcpy(title, rom + 0xA0, 12);
        int r = window_main(title[0] ? title : "GBA");
        if (learn && !trace_save(learn)) { perror(learn); return 1; }
        save_flush();
        script_end(m.frame);
        return r;
    }
    FILE *w = 0;
    u32 bytes = 0, start = m.frame;
    if (wav) { if (!(w = fopen(wav, "wb"))) { perror(wav); return 1; } wav_head(w, 0); }
    while (m.frame - start < frames) {
        if (random) random_keys(m.frame);
        script_step(m.frame);
        script_note(m.frame);
        keys_update();
        run_frame();
        static i16 buf[4096 * 2];
        int got;
        while ((got = audio_take(buf, 4096))) if (w) { fwrite(buf, 4, got, w); bytes += got * 4; }
        if (shots && every && (m.frame - start) % every == 0) shot(shots, m.frame);
        if (hash_every && m.frame % hash_every == 0) printf("%u %016llx\n", m.frame, (unsigned long long)hash_all());
        if (m.crashed) break;
    }
    if (w) { wav_head(w, bytes); fclose(w); }
    if (dump) {                                 /* Register, Palette, Figuren, Bildspeicher, IWRAM, EWRAM hintereinander */
        FILE *f = fopen(dump, "wb");
        if (!f) { perror(dump); return 1; }
        fwrite(m.io, 0x400, 1, f); fwrite(m.pal, 0x400, 1, f); fwrite(m.oam, 0x400, 1, f); fwrite(m.vram, 0x18000, 1, f); fwrite(m.iwram, 0x8000, 1, f); fwrite(m.ewram, 0x40000, 1, f);
        fclose(f);
    }
    if (learn && !trace_save(learn)) { perror(learn); return 1; }
    if (to && !state_save(to)) { perror(to); return 1; }
    save_flush();
    script_end(m.frame);
    if (stats) stats_print();
    double busy = (double)(m.frame - start) * FRAME_CYCLES - t_idle;
    printf("%u Bilder, PC %08x%s, Interpreter %.3f %% der Rechenzeit (%llu Befehle), uebersetzt %llu Aufrufe\n", m.frame, m.cpu.pc, m.crashed ? " (ABGESTUERZT)" : "",
           busy > 0 ? 100 * t_interp / busy : 0, (unsigned long long)n_interp, (unsigned long long)n_native);
    return m.crashed ? 3 : 0;
}

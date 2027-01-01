/* Startprogramm: mit Fenster oder ohne zum Messen und Pruefen */
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "recomp.h"
#include "learn.h"
#include "link.h"
#include "platform.h"
#include "mods.h"
#include "net.h"
#include "pack.h"
#include "profile.h"
#include "video.h"
#include "depth.h"
#include "cube.h"
#include "record.h"
#include "film.h"
int window_main(const char *title);
int start_menu, keep_learning, window_scripted;
const char *capture, *replay;           /* in diese Datei aufzeichnen, diese abspielen */
extern int perf;
char **self_args;                       /* fuer den Neustart mit anderen Mods */
const char *demo_state, *demo_input, *ui_script;
extern int fire_rate;

FILE *res_open(const char *path, const char *mode) {
    if (strncmp(path, "@/", 2)) return fopen(path, mode);
    for (const Embedded *e = embedded; e->name; e++) if (!strcmp(e->name, path)) return fmemopen((void *)e->data, e->end - e->data, "rb");
    return 0;
}
u8 *res_read(const char *path, size_t *n) {
    FILE *f = res_open(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    u8 *d = size >= 0 ? malloc(size + 1) : 0;
    if (d && fread(d, 1, size, f) != (size_t)size) { free(d); d = 0; }
    fclose(f);
    *n = size;
    return d;
}
/* Name aus dem Profil, sonst der Titel im Kopf des Moduls */
void rom_title(char *out, int max) {
    if (*game.name) { snprintf(out, max, "%s", game.name); return; }
    int n = 0;
    for (; n < 12 && n < max - 1 && isprint(rom[0xA0 + n]); n++) out[n] = rom[0xA0 + n];
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
void game_frame(u16 keys) {
    profile_frame();
    m.keys = keys | auto_keys;
    mods_frame();
    keys_update();
    run_frame_verified();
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

/* Ohne Fenster im Netz spielen, zum Pruefen: das Eingabeskript wirkt als eigene Tasten */
static int net_run(int guests, const char *join, u32 frames, int turns, int from_here) {
    struct timespec nap = {0, 1000000};
    if (!(join ? net_join(join) : net_host())) { fprintf(stderr, "Netz: %s\n", net_message()); return 1; }
    for (u32 wait = 0; net_state != NET_PLAYING; wait++) {
        net_poll();
        const char *s = net_message();
        if (net_state == NET_OFF || wait > 60000) { fprintf(stderr, "Netz: %s\n", s ? s : "niemand da"); return 1; }
        if (net_state == NET_HOSTING && net_players() > guests) net_start((NetRules){.turns = turns}, from_here);
        nanosleep(&nap, 0);
    }
    static i16 drop[4096 * 2];
    u16 own = 0;
    u32 last = ~0u, steps = 0;                  /* nach einem Abgleich zaehlt net_frame wieder ab 0 */
    for (u32 idle = 0; net_frame() < frames && idle < 20000; ) {
        net_poll();
        if (net_state != NET_PLAYING) { const char *s = net_message(); fprintf(stderr, "Netz: %s\n", s ? s : "Ende"); return 1; }
        if (net_frame() != last) { u16 now = m.keys; m.keys = own; script_step(steps++); own = m.keys; m.keys = now; net_keys(own); last = net_frame(); }
        if (net_advance()) { idle = 0; audio_take(drop, 4096); } else { idle++; nanosleep(&nap, 0); }
    }
    printf("Netz: Platz %d von %d, Bild %u, Verzoegerung %d, Abgleiche %d, Speicher %016llx\n", net_seat, net_players(), net_frame(), net_delay(), net_resyncs,
           (unsigned long long)fnv(m.ewram, sizeof m.ewram, fnv(m.iwram, sizeof m.iwram, FNV)));
    fflush(stdout);
    for (int i = 0; i < 500 && net_state == NET_PLAYING; i++) { net_poll(); nanosleep(&nap, 0); }        /* die anderen brauchen die letzten Bilder noch */
    net_leave();
    save_flush();
    return 0;
}
/* Ohne Angabe gestartet, etwa per Doppelklick: das Modul, das neben dem Programm liegt */
static const char *own_game(void) {
    static char p[1100];
    ssize_t n = readlink("/proc/self/exe", p, sizeof p - 5);
    if (n <= 0) return 0;
    strcpy(p + n, ".gba");
    return access(p, R_OK) ? 0 : p;
}

static int run(int argc, char **given);
int main(int argc, char **argv) {
    platform_start(argc, argv);
    int r = run(argc, argv);
    platform_end();
    return r;
}
static int run(int argc, char **given) {
    int n = 0;
    while (embedded_args[n]) n++;
    char **argv = calloc(argc + n + 1, sizeof *argv);
    argv[0] = given[0];
    for (int i = 0; i < n; i++) argv[1 + i] = (char *)embedded_args[i];     /* eigene Angaben ueberstimmen eingebaute */
    for (int i = 1; i < argc; i++) argv[n + i] = given[i];
    argc += n;
    self_args = given;
    const char *with[MODS], *save_out = 0, *save_in = 0, *install = 0, *join = 0, *dump_gfx = 0;
    int n_with = 0, use_mods = 1, play = 0, no_learn = 0, guests = 0, turns = 0, cable = 0;
    const char *plug = 0;
    u32 frames = 0, every = 0, hash_every = 0;
    const char *file = 0, *shots = 0, *learn = 0, *wav = 0, *dump = 0, *from = 0, *to = 0, *sav = 0;
    int random = 0, stats = 0;
    const char *film = 0;
    u32 draw = 0;
    int cube_asked = 0;
    for (int i = 1; i < argc; i++) {
#define ARG(x) (!strcmp(argv[i], x) && i + 1 < argc)
        if (ARG("--frames")) frames = atoi(argv[++i]);
        else if (ARG("--shots")) shots = argv[++i];
        else if (ARG("--every")) every = atoi(argv[++i]);
        else if (ARG("--hash")) hash_every = atoi(argv[++i]);
        else if (ARG("--draw")) draw = atoi(argv[++i]);
        else if (ARG("--input")) { window_scripted = 1; if (!script_load(argv[++i])) { perror(argv[i]); return 1; } }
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
        else if (ARG("--mod")) { if (n_with == MODS) return 2; with[n_with++] = argv[++i]; }
        else if (!strcmp(argv[i], "--no-mods")) use_mods = 0;
        else if (ARG("--install-mod")) install = argv[++i];
        else if (ARG("--export-saves")) save_out = argv[++i];
        else if (ARG("--import-saves")) save_in = argv[++i];
        else if (ARG("--autofire")) fire_rate = atoi(argv[++i]);
        else if (ARG("--profile")) { if (!profile_load(argv[++i])) { fprintf(stderr, "Profil %s nicht lesbar\n", argv[i]); return 1; } }
        else if (ARG("--pack")) { if (!pack_load(argv[++i])) { fprintf(stderr, "Grafikpaket %s nicht lesbar\n", argv[i]); return 1; } }
        else if (ARG("--dump-gfx")) pack_dump(dump_gfx = argv[++i]);
        else if (ARG("--capture")) capture = argv[++i];
        else if (ARG("--replay")) replay = argv[++i];
        else if (ARG("--film")) film = argv[++i];
        else if (!strcmp(argv[i], "--rec")) rec_auto = 1;
        else if (ARG("--fps")) { perf = atoi(argv[++i]); if (perf < 0 || perf > 2) perf = 1; }
        else if (ARG("--demo-state")) demo_state = argv[++i];
        else if (ARG("--demo-input")) demo_input = argv[++i];
        else if (ARG("--keys")) ui_script = argv[++i];
        else if (ARG("--net-host")) guests = atoi(argv[++i]);
        else if (ARG("--net-join")) join = argv[++i];
        else if (ARG("--net-port")) net_port = atoi(argv[++i]);
        else if (ARG("--net-turns")) turns = atoi(argv[++i]);
        else if (ARG("--link-host")) cable = atoi(argv[++i]);
        else if (ARG("--link-join")) plug = argv[++i];
        else if (ARG("--link-port")) link_port = atoi(argv[++i]);
        else if (ARG("--verify")) verify_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--play")) play = 1;
        else if (!strcmp(argv[i], "--jit")) jit_on = 1;
        else if (!strcmp(argv[i], "--no-learn")) no_learn = 1;
        else if (!strcmp(argv[i], "--keep-learning")) keep_learning = 1;
        else if (ARG("--aa")) { smooth = atoi(argv[++i]); if (smooth < 0 || smooth > 16 || smooth & (smooth - 1) || smooth == 1) { fprintf(stderr, "--aa: 0, 2, 4, 8 oder 16\n"); return 2; } }
#ifndef HANDHELD
        else if (ARG("--depth")) { depth = atoi(argv[++i]); if (depth < 0 || depth >= DEPTH_N) { fprintf(stderr, "--depth: 0 bis 3\n"); return 2; } if (!light) light = LIGHT_SUN; }
#ifndef NO_CUBE
        else if (ARG("--cube")) { cube = atoi(argv[++i]); if (cube < 0 || cube >= CUBE_N) { fprintf(stderr, "--cube: 0 bis 3\n"); return 2; } cube_asked = 1; if (!light) light = LIGHT_SUN; }
#endif
        else if (ARG("--light")) { light = atoi(argv[++i]); if (light < 0 || light >= LIGHT_N) { fprintf(stderr, "--light: 0 bis 3\n"); return 2; } }
#endif
        else if (!strcmp(argv[i], "--blend")) blend = 1;
        else if (!strcmp(argv[i], "--smooth")) smooth = 4;
        else if (!strcmp(argv[i], "--lcd")) lcd = 1;
        else if (!strcmp(argv[i], "--raster")) raster = 1;
        else if (!strcmp(argv[i], "--interp")) use_translated = 0;
        else if (!strcmp(argv[i], "--stats")) stats = 1;
        else if (argv[i][0] == '-') { fprintf(stderr, "Unbekannte oder unvollstaendige Option %s\n", argv[i]); return 2; }
        else file = argv[i];
    }
    if (film) {
        if (!replay) { fprintf(stderr, "--film braucht --replay AUFZEICHNUNG\n"); return 2; }
        frames = ~0u;
        if (hd < 2) hd = 4;
    }
    if (hd < 1 || hd > MAX_HD) hd = 1;
    if ((smooth || raster || blend) && hd < 2) hd = 4;
    if (!file) file = own_game();
    if (!file) { fprintf(stderr, "Aufruf: %s spiel.gba [Optionen]\n", argv[0]); return 2; }
    if (!rom_load(file)) { fprintf(stderr, "%s: nicht lesbar oder kein GBA-Modul\n", file); return 1; }
    fixed_clock = frames != 0;
    save_detect();
    char path[1200];
    if (sav) save_open(sav);
    else if ((!frames || save_out || save_in) && data_dir()) { snprintf(path, sizeof path, "%s/%s.sav", data_dir(), save_base()); save_open(path); }
    if (save_out || save_in || install) {
        char what[200] = "";
        const char *err = save_out ? saves_export(save_out) : save_in ? saves_import(save_in, what, sizeof what) : mod_install(install, what, sizeof what);
        if (err) { fprintf(stderr, "%s: %s\n", save_out ? save_out : save_in ? save_in : install, err); return 1; }
        printf(save_out ? "Spielstände gespeichert: %s\n" : save_in ? "Eingespielt: %s\n" : "Mod eingerichtet und eingeschaltet: %s\n", save_out ? save_out : what);
        return 0;
    }
    if (stats) interp_count = calloc(0x1024000, 4);
    if (verify_every && !use_translated) verify_every = 0;
    recomp_init();
    for (int i = 0; i < n_with; i++) { const char *err = mod_load(with[i]); if (err) { fprintf(stderr, "Mod %s: %s\n", with[i], err); return 1; } }
    if ((!frames || film) && use_mods && !n_with && !learn) mods_load();
#ifndef NO_CUBE
    if (cube_asked) cube_mod = 1;
#endif
    machine_reset();
    if (learn) trace_start();
    if (keep_learning && frames) {              /* ohne Fenster, zum Pruefen */
        char text[300] = "";
        if (learn_needed() && learn_build()) { while (learn_poll(text, sizeof text)) nanosleep(&(struct timespec){0, 10000000}, 0); printf("Gelerntes: %s\n", text); }
        learn_load();
        learn_begin();
    }
    if (from && !state_load(from)) { fprintf(stderr, "Speicherstand %s passt nicht\n", from); return 1; }
    if (guests || join) {
        audio_on = 0;
        if (!frames) { fprintf(stderr, "--net-host und --net-join brauchen --frames; im Fenster geht es ueber das Startmenue\n"); return 2; }
        return net_run(guests, join, frames, turns, from != 0);
    }
    audio_on = !frames || wav || film;
    if (cable || plug) {
        if (!(plug ? link_join(plug) : link_host(cable))) { fprintf(stderr, "Linkkabel: %s\n", link_message()); return 1; }
        for (int i = 0; frames && link_state != LINK_ON; i++) {          /* ohne Fenster: erst rechnen, wenn alle da sind */
            link_poll();
            if (link_state == LINK_OFF || i > 30000) { const char *s = link_message(); fprintf(stderr, "Linkkabel: %s\n", s ? s : "niemand da"); return 1; }
            nanosleep(&(struct timespec){0, 1000000}, 0);
        }
    }
    if (!frames) {
        char title[80];
        rom_title(title, sizeof title);
        start_menu = !(play || replay || capture || learn || from || window_scripted || dump_gfx || recording());
        keep_learning = !no_learn && !learn && use_translated && n_chunks;
        int r = window_main(*title ? title : "GBA");
        if (learn && !trace_save(learn)) { perror(learn); return 1; }
        save_flush();
        script_end(m.frame);
        if (!pack_dump_save()) { perror(dump_gfx); return 1; }
        return r;
    }
    FILE *w = 0;
    u32 bytes = 0, start = m.frame;
    if (wav) { if (!(w = fopen(wav, "wb"))) { perror(wav); return 1; } wav_head(w, 0); }
    const char *no = capture ? rec_start(capture) : replay ? play_start(replay) : 0;
    if (no) { fprintf(stderr, "%s: %s\n", capture ? capture : replay, no); return 1; }
    if (film && (no = film_open(film))) { fprintf(stderr, "%s: %s\n", film, no); return 1; }
    int filming = 1;
    u32 done = 0;                               /* bei der Wiedergabe springt m.frame */
    if (replay) start = m.frame;
    while (replay ? done < frames : m.frame - start < frames) {
        if (random) random_keys(m.frame);
        script_step(m.frame);
        script_note(m.frame);
        if (!rec_frame()) break;
        done++;
        u16 own = m.keys;
        game_frame(own);
        m.keys = own;
        static i16 buf[4096 * 2];
        int got;
        while ((got = audio_take(buf, 4096))) { if (w) { fwrite(buf, 4, got, w); bytes += got * 4; } if (film && !film_sound(buf, got)) filming = 0; }
        if (film && filming && !film_frame(done, rec_total())) filming = 0;
        if (!filming) break;
        if (shots && every && (m.frame - start) % every == 0) shot(shots, m.frame);
        if (draw) {                             /* Bild fertig rechnen wie im Fenster, zum Messen und Vergleichen */
            static u64 sum = FNV;
            u32 *px;
            int w, h;
            video_image(&px, &w, &h);
            if (m.frame % draw == 0) printf("Bild %u %016llx\n", m.frame, (unsigned long long)(sum = fnv(px, (size_t)w * h * 4, sum)));
        }
        if (hash_every && m.frame % hash_every == 0) printf("%u %016llx\n", m.frame, (unsigned long long)hash_all());
        if (m.crashed) break;
    }
    if (w) { wav_head(w, bytes); fclose(w); }
    if (film) { if ((no = film_close(filming))) { fprintf(stderr, "%s: %s\n", film, no); return 1; } printf("Film fertig: %s\n", film); }
    if (dump) {                                 /* Register, Palette, Figuren, Bildspeicher, IWRAM, EWRAM hintereinander */
        FILE *f = fopen(dump, "wb");
        if (!f) { perror(dump); return 1; }
        fwrite(m.io, 0x400, 1, f); fwrite(m.pal, 0x400, 1, f); fwrite(m.oam, 0x400, 1, f); fwrite(m.vram, 0x18000, 1, f); fwrite(m.iwram, 0x8000, 1, f); fwrite(m.ewram, 0x40000, 1, f);
        fclose(f);
    }
    if (learn && !trace_save(learn)) { perror(learn); return 1; }
    if (keep_learning) learn_save();
    if (!pack_dump_save()) { perror(dump_gfx); return 1; }
    if (to && !state_save(to)) { perror(to); return 1; }
    rec_stop();
    if (replay) { printf("%s: %u Bilder\n", play_result(), done); if (play_differs() && !film) return 4; }
    save_flush();
    script_end(m.frame);
    if (stats) stats_print();
    double busy = (double)(m.frame - start) * FRAME_CYCLES - t_idle;
    if (jit_made) printf("Beim Spielen uebersetzt: %u Stuecke\n", jit_made);
    printf("%u Bilder, PC %08x%s, Interpreter %.3f %% der Rechenzeit (%llu Befehle), uebersetzt %llu Aufrufe\n", m.frame, m.cpu.pc, m.crashed ? " (ABGESTUERZT)" : "",
           busy > 0 ? 100 * t_interp / busy : 0, (unsigned long long)n_interp, (unsigned long long)n_native);
    if (cable || plug) { const char *s = link_message(); printf("Linkkabel: %s\n", link_state == LINK_ON ? "verbunden" : s ? s : "getrennt"); link_leave(); }
    int same = verify_result();
    return m.crashed ? 3 : !same;
}

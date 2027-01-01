/* Fenster, Tonausgabe und Spielschleife (Aufbau wie in amiga-decomp) */
#include <math.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ui.h"
#include "learn.h"
#include "net.h"
#include "link.h"
#include "platform.h"
#include "profile.h"
#include "pack.h"
#include "video.h"
#include "perf.h"
#include "recomp.h"
#include "record.h"
#include "film.h"
#include "gpu.h"
extern const char *demo_state, *demo_input, *ui_script;
extern int start_menu, keep_learning, window_scripted;
extern char **self_args;

static SDL_AudioDeviceID dev;
static void audio_open(void) {
    SDL_AudioSpec want = {.freq = RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 512};
#ifdef HANDHELD
    want.samples = 1024;                      /* bei 512 reisst der Ton ab, wenn der eine Kern voll zu tun hat */
    want.callback = old_callback();
#endif
    if (dev) SDL_CloseAudioDevice(dev);
    dev = SDL_OpenAudioDevice(*set.audio ? set.audio : 0, 0, &want, 0, 0);
    if (!dev && *set.audio) {                 /* gespeichertes Geraet nicht da: Standardgeraet nehmen */
        fprintf(stderr, "Ton: %s nicht verfuegbar, nehme das Standardgeraet\n", set.audio);
        dev = SDL_OpenAudioDevice(0, 0, &want, 0, 0);
    }
    audio_ok = dev != 0;
    if (!dev) fprintf(stderr, "Ton: %s\n", SDL_GetError()); else SDL_PauseAudioDevice(dev, 0);
}
static void audio_frame(int mute) {
    static i16 buf[4096 * 2];
    int n = audio_take(buf, 4096);
    if (!dev || mute) return;
    int queued = SDL_GetQueuedAudioSize(dev) / 4;
    if (queued > RATE / 6) return;            /* Rueckstand begrenzen, sonst hinkt der Ton nach */
    if (!queued) { static const i16 gap[RATE / 20 * 2]; SDL_QueueAudio(dev, gap, sizeof gap); }
    int gain = set.volume * set.volume * 256 / 10000 / (starting ? 3 : 1);
    for (int i = 0; i < n * 2; i++) buf[i] = buf[i] * gain >> 8;
    SDL_QueueAudio(dev, buf, n * 4);
}
static void audio_tone(void) {
    if (!dev) return;
    static i16 t[RATE / 3][2];
    int n = RATE / 3;
    for (int i = 0; i < n; i++) {
        float fade = i < 500 ? i / 500.0f : i > n - 2000 ? (n - i) / 2000.0f : 1;
        t[i][0] = t[i][1] = sinf(i * 6.2831853f * 440 / RATE) * 9000 * fade * set.volume * set.volume / 10000;
    }
    SDL_ClearQueuedAudio(dev);
    SDL_QueueAudio(dev, t, sizeof t);
}
static void audio_drop(void) { static i16 skip[4096 * 2]; while (audio_take(skip, 4096)) {} }

static SDL_FRect picture(SDL_Renderer *r) {
    static const float ratio[ASPECT_N] = {1.5f, 4 / 3.0f, 16 / 9.0f, 0};
    int w, h;
    SDL_GetRendererOutputSize(r, &w, &h);
    if (set.aspect == ASPECT_FILL) return (SDL_FRect){0, 0, w, h};
    float a = ratio[set.aspect], ph = h, pw = h * a;
    if (pw > w) pw = w, ph = w / a;
    if (set.integer && ph >= SCREEN_H) ph = (int)(ph / SCREEN_H) * SCREEN_H, pw = ph * a;
    return (SDL_FRect){(int)((w - pw) / 2), (int)((h - ph) / 2), pw, ph};
}
static void apply_window(SDL_Window *w) {
#ifdef __SWITCH__                               /* fuellt immer den Bildschirm; SDLs Vollbild zeigt dort nur einen Ausschnitt */
    (void)w;
    return;
#endif
    if (SDL_SetWindowFullscreen(w, set.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) fprintf(stderr, "Vollbild: %s\n", SDL_GetError());
}

/* --- Speicherstaende --- */
void state_path(int slot, char *out, size_t n) { snprintf(out, n, "%s/%s.%d.state", data_dir() ? data_dir() : ".", save_base(), slot); }
int state_exists(int slot) { char p[1200]; struct stat s; state_path(slot, p, sizeof p); return !stat(p, &s); }
void state_label(int slot, char *out, size_t n) {
    char p[1200], when[40];
    struct stat s;
    state_path(slot, p, sizeof p);
    if (stat(p, &s)) { snprintf(out, n, "%d: leer", slot); return; }
    strftime(when, sizeof when, "%d.%m.%Y %H:%M", localtime(&s.st_mtime));
    if (slot) snprintf(out, n, "%d: %s", slot, when); else snprintf(out, n, "%s", when);
}
static char toast[200];                      /* Meldung unten im Bild */
static int toast_left;
static void tell(const char *s, int frames) { snprintf(toast, sizeof toast, "%s", s); toast_left = frames; }
static int unsaved, played;                  /* neu begonnenes Spiel; Bilder seit dem Start */
/* Beim Verlassen von selbst sichern. Ein kurzer Blick in ein neues Spiel ueberschreibt den letzten Stand nicht */
static void keep_state(void) {
    char path[1200];
    if (starting || net_state == NET_PLAYING || play_on() || !played || m.crashed || (unsaved && played < 1500 && state_exists(0))) return;
    state_path(0, path, sizeof path);
    if (!state_save(path)) perror(path);
    save_flush();
    played = 0;
}
static int state_action(int save, int slot) {
    char path[1200], s[100];
    state_path(slot, path, sizeof path);
    if (!save && state_exists(slot)) save_keep_old();
    int ok = save ? state_save(path) : state_load(path);
    if (!save && ok) clock_now();             /* die Uhr im Modul ist inzwischen weitergelaufen */
    if (!save && ok) unsaved = 0, played = 1;
    if (!slot) snprintf(s, sizeof s, ok ? "Weiter geht's" : "Weitermachen geht nicht: Der Stand passt nicht zu dieser Version");
    else if (ok) snprintf(s, sizeof s, "Platz %d %s", slot, save ? "gespeichert" : "geladen");
    else snprintf(s, sizeof s, save ? "Platz %d: Speichern ging nicht" : state_exists(slot) ? "Platz %d passt nicht zu dieser Version" : "Platz %d ist leer", slot);
    tell(s, 100);
    if (!save && ok && dev) SDL_ClearQueuedAudio(dev);
    return ok;
}

/* --- Vorfuehrung hinter dem Startmenue: gespeicherter Anfang und Eingabeskript, sonst laeuft der Vorspann des Spiels --- */
static int demo_on;
static u16 script_keys;                      /* vom Eingabeskript gehalten */
static void demo_begin(void) {
    save_mine(0);                            /* der Spielstand auf der Platte bleibt unberuehrt */
    machine_reset();
    profile_reset();
    script_keys = 0;
    demo_on = demo_input != 0;
    if (demo_on && demo_state && !state_load(demo_state)) { fprintf(stderr, "Vorfuehrung: %s passt nicht\n", demo_state); demo_on = 0; machine_reset(); }
}
static void demo_frame(void) {
    if (m.crashed || (demo_on && m.frame >= (script_to ? script_to : script_last + 120))) demo_begin();
    if (demo_on) { m.keys = script_keys; script_step(m.frame); script_keys = m.keys; }
    game_frame(script_keys);
}
static int linked(void) { return link_state == LINK_ON; }
/* --- Aufzeichnung: beginnt und endet mit dem Spiel --- */
extern const char *capture, *replay;
static void rec_follow(void) {
    static int failed;
    char s[120], t[20];
    if (!rec_auto) failed = 0;
    int want = rec_auto && !failed && !starting && !play_on() && net_state == NET_OFF && !link_state;
    if (want && !rec_on() && !menu_open) {
        const char *err = rec_start(capture);
        capture = 0;
        failed = err != 0;
        snprintf(s, sizeof s, err ? "Aufzeichnen geht nicht: %s" : "Bewegungen werden aufgezeichnet", err);
        tell(s, 100);
    } else if (!want && rec_on()) {
        int n = rec_stop();
        rec_clock(n, t, sizeof t);
        snprintf(s, sizeof s, "Aufzeichnung gespeichert: %s min", t);
        if (n) { tell(s, 100); }
    }
}
static const char *rec_line(void) {
    static char s[80];
    char a[20], b[20];
    if (!rec_on() && !play_on()) return 0;
    rec_clock(rec_now(), a, sizeof a); rec_clock(rec_total(), b, sizeof b);
    if (rec_on()) snprintf(s, sizeof s, "Aufzeichnung %s", a); else snprintf(s, sizeof s, "Wiedergabe %s von %s", a, b);
    return s;
}

static int hang_up(void) { SDL_PumpEvents(); return SDL_HasEvent(SDL_QUIT); }          /* waehrend auf den anderen GBA gewartet wird */
static void begin_game(void) { save_mine(1); machine_reset(); profile_reset(); script_keys = 0; if (dev) SDL_ClearQueuedAudio(dev); }

/* --- Vor dem Spiel: einbauen, was der Interpreter beim letzten Mal ausfuehren musste. 0: Fenster geschlossen --- */
static int learn_screen(SDL_Renderer *r) {
    if (!learn_needed() || !learn_build()) return 1;
    char text[300] = "Suche Neues", line[400];
    u64 t0 = SDL_GetTicks64();
    while (learn_poll(text, sizeof text)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            pads_event(&e);
            if (e.type == SDL_QUIT) { learn_stop(); return 0; }
            if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) { learn_stop(); return 1; }
        }
        int w, h;
        SDL_GetRendererOutputSize(r, &w, &h);
        SDL_SetRenderDrawColor(r, 20, 26, 40, 255);
        SDL_RenderClear(r);
        const char *head = "Neu Gelerntes wird eingebaut";
        float k = h / 20.0f / FONT_H;
        if (k * FONT_W * 60 > w) k = w / 60.0f / FONT_W;
        ui_text(r, (w - ui_columns(head) * FONT_W * k) / 2, h / 2 - 2 * FONT_H * k, k, 0xE0A030, head);
        snprintf(line, sizeof line, "%s · %d s", text, (int)((SDL_GetTicks64() - t0) / 1000));
        ui_text(r, (w - ui_columns(line) * FONT_W * k) / 2, h / 2, k, 0xC8D0DC, line);
        ui_banner(r, "Esc: überspringen, beim nächsten Start geht es weiter");
        SDL_RenderPresent(r);
        SDL_Delay(30);
    }
    fprintf(stderr, "Gelerntes: %s\n", text);
    if (!strncmp(text, "Einbauen ging", 13)) tell(text, 300);
    return 1;
}

/* --- Bedienung aus einer Datei, zum Pruefen des Fensters: "BILD key Return", "BILD shot DATEI", "BILD quit" --- */
static FILE *ui_file;
static char ui_line[1200], ui_drop[1100];
static void ui_replay(SDL_Renderer *r, int n) {
    if (!ui_file) return;
    for (;;) {
        char what[20], arg[1100] = "";
        int at;
        if (!*ui_line && !fgets(ui_line, sizeof ui_line, ui_file)) { fclose(ui_file); ui_file = 0; return; }
        if (sscanf(ui_line, "%d %19s %1099[^\r\n]", &at, what, arg) < 2) { *ui_line = 0; continue; }
        if (at > n) return;
        *ui_line = 0;
        SDL_Event e;
        memset(&e, 0, sizeof e);
        SDL_Scancode s = SDL_GetScancodeFromName(arg);
        for (int up = 0; up < 2; up++) if (!strcmp(what, "key") || !strcmp(what, up ? "up" : "down")) {
            e.type = up ? SDL_KEYUP : SDL_KEYDOWN;
            e.key.keysym = (SDL_Keysym){.scancode = s, .sym = SDL_GetKeyFromScancode(s)};
            SDL_PushEvent(&e);
        }
        if (!strcmp(what, "drop")) snprintf(ui_drop, sizeof ui_drop, "%s", arg);     /* sdl2-compat vertraegt kein eingespeistes SDL_DROPFILE */
        if (!strcmp(what, "quit")) { e.type = SDL_QUIT; SDL_PushEvent(&e); }
        if (!strcmp(what, "shot")) {
            int w, h;
            SDL_GetRendererOutputSize(r, &w, &h);
            u8 *px = malloc((size_t)w * h * 3);
            FILE *o = fopen(arg, "wb");
            if (px && o && !SDL_RenderReadPixels(r, 0, SDL_PIXELFORMAT_RGB24, px, w * 3)) { fprintf(o, "P6\n%d %d\n255\n", w, h); fwrite(px, 3, (size_t)w * h, o); }
            if (o) fclose(o);
            free(px);
        }
    }
}

/* Gespeicherte Bildeinstellungen gehen den Angaben beim Start vor */
static void saved_view(void) {
    if (set.scale > 0) hd = set.scale;
    if (set.smooth >= 0) smooth = set.smooth;
    if (set.lcd >= 0) lcd = set.lcd;
    if (set.raster >= 0) raster = set.raster;
    if (set.blend >= 0) blend = set.blend;
#ifdef HANDHELD                                 /* 2-fach mit Glaettung kostet auf dem RG350M ueber 40 ms je Bild. Den Bildschirm fuellt der Grafikchip */
    hd = 1; smooth = raster = blend = 0;
#endif
}
#ifdef HANDHELD
/* Das naechste Bild des Spiels rechnen, waehrend dieser Faden auf Grafikchip und Bildwechsel wartet. Nach ahead_wait gehoert alles wieder ihm */
#include <pthread.h>
#include <semaphore.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
static sem_t ahead_go, ahead_done;
static int ahead_runs, ahead_ready;
static u64 ahead_time;
static void *ahead_work(void *arg) {
    (void)arg;
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 10);      /* Ausgabe geht vor: sie hat nur kurz zu tun, muss aber puenktlich sein */
    for (;;) {
        while (sem_wait(&ahead_go)) {}
        u64 t = perf_now();
        game_frame(m.keys);
        ahead_time = perf_now() - t;
        sem_post(&ahead_done);
    }
    return 0;
}
static int ahead_start(void) {
    if (!ahead_ready) {
        pthread_t t;
        pthread_attr_t a;
        sem_init(&ahead_go, 0, 0); sem_init(&ahead_done, 0, 0);
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 8 << 20);
        ahead_ready = pthread_create(&t, &a, ahead_work, 0) ? -1 : 1;
    }
    if (ahead_ready < 0) return 0;
    ahead_runs = 1;
    sem_post(&ahead_go);
    return 1;
}
static void ahead_wait(void) {
    if (!ahead_runs) return;
    while (sem_wait(&ahead_done)) {}
    ahead_runs = 0;
    perf_add(PERF_GAME, ahead_time);
}
#else
enum { ahead_runs = 0 };
static int ahead_start(void) { return 0; }
static void ahead_wait(void) {}
#endif
int window_main(const char *title) {
#ifdef SDL_HINT_APP_NAME
    SDL_SetHint(SDL_HINT_APP_NAME, "gbadecomp");
#endif
    link_idle = hang_up;
#ifdef SDL_HINT_RENDER_BATCHING
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");   /* steht SDL_RENDER_DRIVER in der Umgebung, schickt SDL sonst jeden Buchstaben einzeln zum Grafikchip */
#endif
#ifdef __SWITCH__
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
#endif
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) fprintf(stderr, "Ton: %s\n", SDL_GetError());
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) fprintf(stderr, "Controller: %s\n", SDL_GetError());
    settings_load();
    pads_start();
    if (set.perf >= 0) perf = set.perf;
    if (set.record >= 0) rec_auto = set.record;
    if (capture) rec_auto = 1;
    saved_view();
    if (ui_script && !(ui_file = fopen(ui_script, "r"))) { perror(ui_script); return 1; }
    int hurry = ui_file != 0;                  /* beim Pruefen nicht auf die Uhr warten */
    char head[400];
    snprintf(head, sizeof head, "%s - " MENU_KEY ": Einstellungen", title);
    int wide, high;
    platform_window(&wide, &high);
    SDL_Window *w = SDL_CreateWindow(head, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, wide, high, SDL_WINDOW_RESIZABLE);
#ifdef HANDHELD                                /* das Geraet gibt "opengles" vor, Shader kann erst opengles2 */
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "opengles2", SDL_HINT_OVERRIDE);
#endif
    SDL_Renderer *r = w ? SDL_CreateRenderer(w, -1, 0) : 0;
#ifdef HANDHELD
    if (w && !r) { SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "", SDL_HINT_OVERRIDE); r = SDL_CreateRenderer(w, -1, 0); }
#endif
    if (!r) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_RendererInfo about;
    u32 format = SDL_PIXELFORMAT_ARGB8888;     /* OpenGL ES 1 kennt nur ABGR und liesse sonst jedes Bild umrechnen */
    if (!SDL_GetRendererInfo(r, &about)) for (u32 i = 0, had = 0; i < about.num_texture_formats && !had; i++) {
        if (about.texture_formats[i] == SDL_PIXELFORMAT_ARGB8888) had = 1, format = SDL_PIXELFORMAT_ARGB8888;
        else if (about.texture_formats[i] == SDL_PIXELFORMAT_ABGR8888) format = SDL_PIXELFORMAT_ABGR8888;
    }
    if (gpu_start(r)) format = SDL_PIXELFORMAT_ABGR8888;
    red_low = format == SDL_PIXELFORMAT_ABGR8888;
    ui_init(r);
#ifdef HANDHELD
    set.fullscreen = 1;
#endif
    if (set.fullscreen) apply_window(w);
#ifdef HANDHELD
    if (keep_learning) jit_on = set.learn;
#endif
    if (keep_learning && set.learn) {
        if (!learn_screen(r)) { SDL_Quit(); return 0; }
        learn_load();
        learn_begin();
    }
    audio_open();
    SDL_Texture *t = 0;
    int tw = 0, th = 0, t_hd = 0, shown = 0, was = net_state, late = 0;
    u64 freq = SDL_GetPerformanceFrequency(), due = SDL_GetPerformanceCounter(), drawn = 0;
    unsaved = 1;
    if (start_menu && set.start && !replay) { if (demo_input) script_load(demo_input); menu_start(); demo_begin(); }
    else unsaved = !window_scripted;
    int from_cli = replay != 0;                /* --replay: danach ist Schluss */
    if (from_cli) { const char *err = play_start(replay); if (err) { fprintf(stderr, "%s: %s\n", replay, err); SDL_Quit(); return 1; } }
    int run = 1, loops = 0, reload = 0, dropped = 0, skip = 0;        /* skip: das naechste Bild nicht zeichnen; dropped: wie viele das schon in Folge sind */
#define DO(what) do { \
        switch (what) { \
        case DO_CLOSE: menu_open = 0; input_release(); break; \
        case DO_RESTART: \
            menu_open = 0; input_release(); unsaved = 1; played = 0; save_flush(); \
            if (play_on()) { play_start(replay); break; } \
            if (net_state == NET_PLAYING) net_start((NetRules){.turns = turn_times[set.turns]}, 0); else { begin_game(); rec_mark(); } \
            break; \
        case DO_PLAY: input_release(); unsaved = 1; played = 0; menu_open = starting = shown = 0; begin_game(); break; \
        case DO_TITLE: input_release(); link_leave(); keep_state(); rec_stop(); play_stop(); net_leave(); was = NET_OFF; menu_start(); demo_begin(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_NET: { \
            int slot_ = menu_from(); \
            begin_game(); \
            if (slot_ >= 0 && !state_action(0, slot_)) { demo_begin(); menu_note(toast); toast_left = 0; break; } \
            net_start((NetRules){.turns = turn_times[set.turns]}, slot_ >= 0); break; } \
        case DO_REPLAY: { \
            input_release(); \
            const char *e_ = play_start(replay = menu_replay()); \
            if (e_) { demo_begin(); menu_note(e_); break; } \
            menu_open = starting = 0; shown = 1000; \
            tell("Wiedergabe · " MENU_KEY ": Menü", 150); \
            if (dev) SDL_ClearQueuedAudio(dev); break; } \
        case DO_QUIT: run = 0; break; \
        case DO_RELOAD: run = 0; reload = 1; break; \
        case DO_AUDIO: audio_open(); audio_tone(); break; \
        case DO_TONE: audio_tone(); break; \
        case DO_WINDOW: apply_window(w); break; \
        case DO_MENU: input_release(); menu_show(); if (dev) SDL_ClearQueuedAudio(dev); break; \
        case DO_SAVE: case DO_LOAD: case DO_CONTINUE: \
            if (net_state == NET_PLAYING) { tell("Speicherstände gehen im Netzwerkspiel nicht", 100); break; } \
            if (play_on()) { tell("Speicherstände gehen bei der Wiedergabe nicht", 100); break; } \
            if (linked()) { tell("Mit eingestecktem Linkkabel gehen keine Speicherstände", 100); break; } \
            if (starting) { \
                input_release(); begin_game(); \
                if (state_action(0, (what) == DO_CONTINUE ? 0 : set.slot)) { menu_open = starting = 0; shown = 1000; input_release(); } else { demo_begin(); menu_note(toast); toast_left = 0; } \
                break; \
            } \
            menu_open = 0; input_release(); if (state_action((what) == DO_SAVE, set.slot) && (what) == DO_LOAD) rec_mark(); input_release(); break; \
        } } while (0)
    while (run) {
        SDL_Event e;
        int todo, blank = no_picture;          /* blank: das zuletzt gerechnete Bild wurde nicht gezeichnet */
        no_picture = skip;
        video_corners = gpu_on && set.gpu;
        perf_lap(PERF_WAIT);
        ui_replay(r, loops++);
        while (SDL_PollEvent(&e)) {
            pads_event(&e);
            if (e.type == SDL_QUIT) run = 0;
            else if (e.type == SDL_DROPFILE) { snprintf(ui_drop, sizeof ui_drop, "%s", e.drop.file); SDL_free(e.drop.file); }
            else if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_F11) { set.fullscreen ^= 1; apply_window(w); settings_save(); }
            else if (menu_open) { todo = menu_event(&e); DO(todo); }
            else if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_F12) { if (!e.key.repeat) DO(DO_MENU); }
            else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) input_key(&e.key);
            else if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) input_release();
        }
        char film[300];
        if (film_poll(film, sizeof film)) { if (menu_open) menu_note(film); else if (!film_busy()) tell(film, 250); }
        if (*ui_drop) {
            if (starting && net_state == NET_OFF) { todo = menu_drop(ui_drop); DO(todo); }
            else tell("Spielstände und Mods nimmt das Startmenü an: " MENU_KEY ", „Zum Startmenü“", 250);
            *ui_drop = 0;
        }
        todo = menu_open ? menu_tick() : input_poll();
        DO(todo);
        SDL_ShowCursor(menu_open ? SDL_ENABLE : SDL_DISABLE);
        net_poll();
        if (net_state == NET_PLAYING && was != NET_PLAYING) {        /* es geht los */
            char s[160];
            net_search_end();
            menu_open = starting = shown = 0;
            input_release();
            if (dev) SDL_ClearQueuedAudio(dev);
            snprintf(s, sizeof s, "Netzwerkspiel: du bist Spieler %d von %d · " MENU_KEY ": Menü", net_seat + 1, net_players());
            tell(s, 250);
        }
        if (!starting && net_state == NET_OFF) link_poll();
        const char *news = net_message();
        if (!news) news = link_message();
        if (news) tell(news, 200);
        if (was == NET_PLAYING && net_state != NET_PLAYING) { input_release(); menu_start(); demo_begin(); }
        if (menu_open && news) { menu_note(news); toast_left = 0; }
        was = net_state;
        rec_follow();
        int moved = 0, fast = 0, seen = -1;
        static u32 *px; static int pw, ph, from, to;
        if (net_state == NET_PLAYING) {       /* laeuft auch bei offenem Menue weiter, sonst staenden alle */
            net_keys(menu_open ? 0 : input_keys);
            late = net_behind() > net_delay() / 2 + 2 ? late + 1 : 0;
            moved = net_advance();
            if (late > 30 && moved) { late = 0; audio_drop(); net_advance(); }
        } else if (starting) { demo_frame(); moved = 1; }
        else if (!menu_open || !t || link_state) {          /* im Menue steht das Spiel still */
            m.keys = script_keys; script_step(m.frame); script_keys = m.keys;
            if (!menu_open) m.keys |= input_keys;
            script_note(m.frame);
            if (!rec_frame()) {
                if (from_cli) { printf("%s\n", play_result()); run = 0; }
                else { char s_[160]; snprintf(s_, sizeof s_, "%s", play_result()); DO(DO_TITLE); menu_note(s_); }
                continue;
            }
            fast = input_warp && !link_state;
#ifdef HANDHELD
            if (t && !hurry && !fast && !menu_open && !link_state) {      /* gezeigt wird das vorige Bild, das neue entsteht nebenher */
                seen = !blank;
                if (seen) { video_image(&px, &pw, &ph); video_changed(&from, &to); }
                audio_frame(0);
                perf_lap(PERF_PICTURE);
                if (++played % 60 == 0) save_flush();
                learn_tick();                  /* vorher: gleich gehoert der Spielstand dem anderen Faden */
                if (!ahead_start()) game_frame(m.keys);
            } else
#endif
            { game_frame(m.keys); if (++played % 60 == 0) save_flush(); }
            moved = 1;
        }
        if (moved && !ahead_runs) learn_tick();
        u64 now = SDL_GetPerformanceCounter();
        if (fast && !ui_file) {               /* vorspulen: nur ab und zu zeichnen */
            audio_drop();
            due = now;
            if (now - drawn < freq / 30) { perf_lap(PERF_GAME); perf_loop(m.frame, 0, n_interp); continue; }
        } else if (!ahead_runs) audio_frame(menu_open && !starting && net_state != NET_PLAYING && !link_state);
        perf_lap(PERF_GAME);
        int done = seen >= 0;                  /* Bild ist schon fertig */
        if (!done) seen = !no_picture;
        if (seen) {
        static int by_gpu;
        if (!done) from = to = 0;
        SDL_FRect dst = picture(r);
        hd_limit = (int)(dst.h + SCREEN_H - 1) / SCREEN_H;        /* feiner als der Bildschirm zu rechnen, kostet nur Zeit; gilt ab dem naechsten Bild */
        if (hd_limit < 1) hd_limit = 1; else if (hd_limit > MAX_HD) hd_limit = MAX_HD;
        if (!done && (moved || menu_open || !t)) { video_image(&px, &pw, &ph); video_changed(&from, &to); }
        perf_lap(PERF_PICTURE);        /* im Menue koennen sich die Bildeinstellungen aendern */
        if (!t || pw != tw || ph != th || t_hd != hd) {
            if (t) SDL_DestroyTexture(t);
            #ifdef HANDHELD
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");        /* 240 auf 320 Punkte: sonst sind die Spalten verschieden breit */
#else
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, hd > 1 ? "1" : "0");
#endif
            t = SDL_CreateTexture(r, format, SDL_TEXTUREACCESS_STREAMING, tw = pw, th = ph);
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
            from = 0; to = ph; t_hd = hd;
        }
        if (by_gpu != (gpu_on && set.gpu)) { by_gpu ^= 1; from = 0; to = ph; }
        if (by_gpu) gpu_picture(r, px, from, to, &dst);
        else {
        if (to > from) SDL_UpdateTexture(t, &(SDL_Rect){0, from, pw, to - from}, px + (size_t)from * pw, pw * 4);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        SDL_RenderCopyF(r, t, 0, &dst);
        }
        if (moved) shown++;
        perf_draw(r, rec_line());
        if (menu_open) menu_draw(r);
        else if (toast_left) { toast_left--; ui_banner(r, toast); }
        else if (net_turn() >= 0 && !(net_frame() / 120 % 4)) { char s_[80]; if (net_turn() == net_seat) snprintf(s_, sizeof s_, "Du steuerst"); else snprintf(s_, sizeof s_, "Spieler %d steuert", net_turn() + 1); ui_banner(r, s_); }
        else if (net_lag() > 700) ui_banner(r, "Warte auf die Mitspieler ...");
        else if (m.crashed) ui_banner(r, "Das Programm ist stehengeblieben · " MENU_KEY ": Neu starten oder Stand laden");
        else if (profile_hint()) ui_banner(r, profile_hint());
        else if (shown < 500 && *game.info) ui_banner(r, game.info);
        else if (shown < 400) ui_banner(r,
#if defined(HANDHELD) || defined(__SWITCH__)
            "Knöpfe wie beschriftet · " MENU_KEY ": Menü, dort auch Speichern"
#else
            "Pfeile · X: A · Y/Z: B · A/S: L/R · Enter: Start · Rücktaste: Select · F5/F7: Stand · Tab: vorspulen · F12: Menü"
#endif
            );
        if (hurry) ui_replay(r, loops);        /* Bildschirmfotos vor dem Umschalten */
#ifdef HANDHELD
        gpu_flush(r);
#endif
        SDL_RenderPresent(r);
        drawn = now;
        }
        perf_lap(PERF_OUTPUT);
        ahead_wait();
        perf_loop(m.frame, seen, n_interp);
        if (hurry) { if (net_state != NET_OFF || menu_open) SDL_Delay(1); continue; }
        due += freq * FRAME_CYCLES / CLOCK;
        now = SDL_GetPerformanceCounter();
        /* Rechner zu langsam: Bilder auslassen statt das Spiel zu bremsen, hoechstens drei hintereinander */
        skip = now > due + freq / 50 && dropped < 3 && t && !menu_open && net_state == NET_OFF;
        dropped = skip ? dropped + 1 : 0;
        if (now > due + freq / 5) due = now;   /* zu weit zurueck: nicht nachholen */
#ifdef HANDHELD
        /* Den Takt gibt der Bildwechsel (60 je Sekunde), auf den die Ausgabe ohnehin wartet. Wer nach der Uhr des GBA (59,73) wartet, verpasst ihn je
           nach Lage um Haaresbreite und zeigt dann nur jedes zweite Bild. Laeuft das Spiel anderthalb Bilder voraus, wird einmal eins gewartet */
        u64 frame = freq * FRAME_CYCLES / CLOCK;
        if (seen && !menu_open && due > now && due - now < frame * 3 / 2) continue;
        if (seen && !menu_open && due > now) { SDL_Delay(frame * 1000 / freq); continue; }
#endif
        while ((now = SDL_GetPerformanceCounter()) < due) SDL_Delay((due - now) * 1000 / freq > 1 ? (due - now) * 1000 / freq - 1 : 0);
    }
    keep_state();
    rec_stop(); play_stop(); film_stop();
    net_leave();
    link_leave();
    learn_save();
    if (dev) SDL_CloseAudioDevice(dev);
    SDL_Quit();
    if (reload && !hurry) {                    /* Mods wirken von Anfang an: Programm noch einmal beginnen */
        platform_again(self_args);
        perror("Neuladen");
    }
    return 0;
}

/* Eingabe: frei belegbare Tastatur und Controller, Einstellungsdatei (aus amiga-decomp uebernommen) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ui.h"
#include "platform.h"
#include "profile.h"
#include "net.h"

const char *action_name[A_N] = {"Hoch", "Runter", "Links", "Rechts", "A", "B", "L", "R", "Start", "Select", "A schnell (halten)", "B schnell (halten)",
                                "Stand speichern", "Stand laden", "Vorspulen (halten)", "Dieses Menü"};
static const char *action_id[A_N] = {"hoch", "runter", "links", "rechts", "a", "b", "l", "r", "start", "select", "schnell_a", "schnell_b", "sichern", "laden", "vorspulen", "menue"};
static const u16 key_bit[A_STICK] = {64, 128, 32, 16, 1, 2, 512, 256, 8, 4};
Settings set;
Pad pads[PADS];
int n_pads, input_warp;
static PadMap maps[32];
static int n_maps, last_pad, swallow;
static u8 down[SDL_NUM_SCANCODES];           /* gedrueckte Tasten des Rechners */
static u8 act_down[A_N];
u16 input_keys;
static u64 latched2;                         /* dasselbe fuer die zweite Tastaturbelegung */
static u64 latched;                          /* Aktionen, die seit dem letzten Bild kurz gedrueckt wurden */

/* -- Belegungen -------------------------------------------------------- */
void keys_default(void) {
#ifdef HANDHELD                                 /* RG350M: Knoepfe melden sich als Tasten. A Strg, B Alt, X Leer, Y Umschalt, L1 Tab, R1 Rueck, L2/R2 Bild auf/ab, Knopf Ein/Aus Pos1 */
    static const int d[A_N][2] = {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT}, {SDL_SCANCODE_LCTRL}, {SDL_SCANCODE_LALT},
        {SDL_SCANCODE_TAB}, {SDL_SCANCODE_BACKSPACE}, {SDL_SCANCODE_RETURN}, {SDL_SCANCODE_ESCAPE}, {SDL_SCANCODE_LSHIFT}, {0}, {SDL_SCANCODE_PAGEUP}, {SDL_SCANCODE_PAGEDOWN},
        {0}, {SDL_SCANCODE_SPACE, SDL_SCANCODE_HOME}};
#else
    static const int d[A_N][2] = {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT}, {SDL_SCANCODE_X}, {SDL_SCANCODE_Z},
        {SDL_SCANCODE_A}, {SDL_SCANCODE_S}, {SDL_SCANCODE_RETURN}, {SDL_SCANCODE_BACKSPACE}, {SDL_SCANCODE_D}, {SDL_SCANCODE_C}, {SDL_SCANCODE_F5}, {SDL_SCANCODE_F7},
        {SDL_SCANCODE_TAB, SDL_SCANCODE_F9}, {SDL_SCANCODE_ESCAPE}};
#endif
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) set.key[a][s] = (Bind){d[a][s] ? B_KEY : B_NONE, d[a][s]};
}
void keys2_default(void) {
#ifdef HANDHELD
    memset(set.key2, 0, sizeof set.key2);
    return;
#endif
    static const int d[A_STICK] = {SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_2, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_PERIOD,
        SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_KP_PLUS};
    for (int a = 0; a < A_STICK; a++) set.key2[a] = (Bind){B_KEY, d[a]};
}
void pad_default(PadMap *m) {
    memset(m->b, 0, sizeof m->b);
#define P(a, s, k, i) m->b[a][s] = (Bind){k, i}
#ifdef HANDHELD                                 /* nur der Analogknueppel, alle Knoepfe sind Tasten */
    if (m->raw) { for (int i = 0; i < 4; i++) P(i, 0, B_AXIS, 3 - i); return; }
#endif
    for (int i = 0; i < 4; i++) {
        static const int axis[4] = {3, 2, 1, 0};           /* hoch runter links rechts */
        P(i, 0, m->raw ? B_HAT : B_BUTTON, m->raw ? i : SDL_CONTROLLER_BUTTON_DPAD_UP + i);
        P(i, 1, B_AXIS, axis[i]);
    }
    if (m->raw) { static const int k[6] = {A_A, A_B, A_L, A_R, A_SELECT, A_START}, b[6] = {1, 0, 4, 5, 8, 9}; for (int i = 0; i < 6; i++) P(k[i], 0, B_BUTTON, b[i]); P(A_MENU, 0, B_BUTTON, 3); return; }
    P(A_A, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_A); P(A_B, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_X); P(A_B, 1, B_BUTTON, SDL_CONTROLLER_BUTTON_B);
    P(A_L, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_LEFTSHOULDER); P(A_R, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    P(A_START, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_START); P(A_SELECT, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_BACK);
#ifdef __SWITCH__                               /* SDL nennt den unteren Knopf A, auf der Switch steht dort B: nach Aufschrift belegen. Start ist +, Menue X */
    P(A_A, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_B); P(A_B, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_A); P(A_B, 1, B_BUTTON, SDL_CONTROLLER_BUTTON_X);
#endif
    P(A_MENU, 0, B_BUTTON, SDL_CONTROLLER_BUTTON_Y); P(A_MENU, 1, B_BUTTON, SDL_CONTROLLER_BUTTON_GUIDE);
    P(A_WARP, 0, B_AXIS, SDL_CONTROLLER_AXIS_TRIGGERRIGHT * 2); P(A_AUTO, 0, B_AXIS, SDL_CONTROLLER_AXIS_TRIGGERLEFT * 2);
}
void bind_set(Bind t[A_N][2], int action, int slot, Bind b) {
    if (b.kind) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)     /* nichts doppelt belegen */
        if (t[a][s].kind == b.kind && t[a][s].id == b.id) t[a][s] = (Bind){0};
    t[action][slot] = b;
}
void bind_name(const Bind *b, const Pad *p, char *out, int max) {
    static const char *dir[4] = {"hoch", "runter", "links", "rechts"};
    static const char *btn[] = {"A", "B", "X", "Y", "Back", "Guide", "Start", "Stick L", "Stick R", "LB", "RB", "Kreuz hoch", "Kreuz runter", "Kreuz links", "Kreuz rechts"};
    static const char *axis[] = {"Stick rechts", "Stick links", "Stick runter", "Stick hoch", "R-Stick rechts", "R-Stick links", "R-Stick runter", "R-Stick hoch", "LT", "LT-", "RT", "RT-"};
    int raw = p && p->map && p->map->raw;
    switch (b->kind) {
    case B_KEY: {
        const char *n = SDL_GetKeyName(SDL_GetKeyFromScancode(b->id));
        static const struct { int s; const char *n; } de[] = {{SDL_SCANCODE_UP, "Pfeil hoch"}, {SDL_SCANCODE_DOWN, "Pfeil runter"}, {SDL_SCANCODE_LEFT, "Pfeil links"},
            {SDL_SCANCODE_RIGHT, "Pfeil rechts"}, {SDL_SCANCODE_LCTRL, "Strg links"}, {SDL_SCANCODE_RCTRL, "Strg rechts"}, {SDL_SCANCODE_LSHIFT, "Umschalt links"},
            {SDL_SCANCODE_RSHIFT, "Umschalt re."}, {SDL_SCANCODE_LALT, "Alt"}, {SDL_SCANCODE_RALT, "AltGr"}, {SDL_SCANCODE_SPACE, "Leertaste"}, {SDL_SCANCODE_RETURN, "Enter"},
            {SDL_SCANCODE_KP_ENTER, "Enter (Ziffern)"}, {SDL_SCANCODE_ESCAPE, "Esc"}, {SDL_SCANCODE_BACKSPACE, "Rücktaste"}, {SDL_SCANCODE_DELETE, "Entf"}, {SDL_SCANCODE_SCROLLLOCK, "Rollen"}, {SDL_SCANCODE_TAB, "Tab"}};
        for (unsigned i = 0; i < sizeof de / sizeof *de; i++) if (de[i].s == b->id) n = de[i].n;
        if (n && *n) snprintf(out, max, "%s", n); else snprintf(out, max, "Taste %d", b->id);
        break; }
    case B_BUTTON: if (!raw && b->id < 15) snprintf(out, max, "%s", btn[b->id]); else snprintf(out, max, "Knopf %d", b->id + 1); break;
    case B_AXIS: if (!raw && b->id < 12) snprintf(out, max, "%s", axis[b->id]); else snprintf(out, max, "Achse %d%c", b->id / 2 + 1, b->id & 1 ? '-' : '+'); break;
    case B_HAT: snprintf(out, max, "Kreuz %s", dir[b->id & 3]); break;
    default: snprintf(out, max, "–");
    }
}
static PadMap *map_for(const char *guid, int raw) {
    for (int i = 0; i < n_maps; i++) if (!strcmp(maps[i].guid, guid) && maps[i].raw == raw) return &maps[i];
    PadMap *m = &maps[n_maps < 32 ? n_maps++ : 31];
    snprintf(m->guid, sizeof m->guid, "%s", guid);
    m->raw = raw;
    pad_default(m);
    return m;
}


/* -- Einstellungsdatei ------------------------------------------------- */
static void config_path(char *out, int max) {
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char dir[400];
    if (x && *x) snprintf(dir, sizeof dir, "%s", x); else snprintf(dir, sizeof dir, "%s/.config", h ? h : ".");
    mkdir(dir, 0755);
    snprintf(out, max, "%s/gbadecomp", dir);
    mkdir(out, 0755);
    snprintf(out, max, "%s/gbadecomp/einstellungen.txt", dir);
}
static struct { const char *name; int *v, lo, hi; } numbers[] = {
    {"vollbild", &set.fullscreen, 0, 1}, {"vsync", &set.vsync, 0, 1}, {"seitenverhaeltnis", &set.aspect, 0, ASPECT_N - 1}, {"ganzzahlig", &set.integer, 0, 1},
    {"lautstaerke", &set.volume, 0, 100}, {"hd", &set.scale, -1, MAX_HD}, {"glaetten", &set.smooth, -1, 16}, {"verlauf", &set.blend, -1, 1}, {"lcd", &set.lcd, -1, 1}, {"raster", &set.raster, -1, 1}, {"grafikchip", &set.gpu, 0, 1}, {"raum", &set.depth, -1, 3}, {"licht", &set.light, -1, 3}, {"wuerfel", &set.cube, -1, 3}, {"wuerfelblick", &set.cube_view, 0, 3},
    {"dauerfeuer", &set.autofire, 0, 3}, {"dauerfeuer_tasten", &set.autokeys, 0, 2}, {"platz", &set.slot, 1, SLOTS}, {"reihum", &set.turns, 0, 4},
    {"startmenue", &set.start, 0, 1}, {"leistungsanzeige", &set.perf, -1, 2}, {"aufzeichnen", &set.record, -1, 1}, {"weiterlernen", &set.learn, 0, 1}};
/* Steuerung je Spiel: "spiel <Kennung> eingabe geraete..."; Zeilen anderer Spiele bleiben stehen */
static char others[400][120];
static int n_others;
static int game_line(const char *line) {
    unsigned long long id;
    int v, w[DEVICES], used = 0;
    if (sscanf(line, "spiel %llx %d%n", &id, &v, &used) != 2) return 0;
    if (id != rom_id()) { if (n_others < 400) snprintf(others[n_others++], sizeof *others, "%s", line); return 0; }
    for (int i = 0; i < DEVICES; i++) { int n = 0; if (sscanf(line + used, "%d%n", &w[i], &n) != 1 || w[i] & ~1) return 0; used += n; }
    if (v < 0 || v > SRC_PAD) return 0;
    set.source = v;
    memcpy(set.off, w, sizeof set.off);
    return 1;
}
#define N_NUMBERS (int)(sizeof numbers / sizeof *numbers)
void settings_load(void) {
    char path[512], line[300], a[40], guid[40];
    set = (Settings){.volume = 100, .vsync = 1, .slot = 1, .start = 1, .gpu = 1, .perf = -1, .record = -1, .learn = 1, .scale = -1, .smooth = -1, .lcd = -1, .raster = -1, .blend = -1, .depth = -1, .light = -1, .cube = -1};
    keys_default();
    keys2_default();
    n_others = 0;
    config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        int v, s, k, i, raw;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "spiel ", 6)) { game_line(line); continue; }
        if (sscanf(line, "taste2 %39s %d %d", a, &k, &i) == 3) {
            for (int n = 0; n < A_STICK; n++) if (!strcmp(a, action_id[n]) && i >= 0 && i < SDL_NUM_SCANCODES) set.key2[n] = (Bind){k == B_KEY ? B_KEY : B_NONE, i};
            continue;
        }
        if (!strncmp(line, "audio ", 6)) { snprintf(set.audio, sizeof set.audio, "%.127s", line + 6); continue; }
        if (!strncmp(line, "netz ", 5)) { snprintf(set.address, sizeof set.address, "%.63s", line + 5); continue; }
        if (!strncmp(line, "controller ", 11)) { snprintf(set.guid, sizeof set.guid, "%.39s", line + 11); continue; }
        if (!strncmp(line, "controllername ", 15)) { snprintf(set.pad_name, sizeof set.pad_name, "%.79s", line + 15); continue; }
        if (sscanf(line, "taste %39s %d %d %d", a, &s, &k, &i) == 4 && (s & ~1) == 0) {
            for (int n = 0; n < A_N; n++) if (!strcmp(a, action_id[n]) && i >= 0 && i < SDL_NUM_SCANCODES) set.key[n][s] = (Bind){k == B_KEY ? B_KEY : B_NONE, i};
        } else if (sscanf(line, "pad %39s %d %39s %d %d %d", guid, &raw, a, &s, &k, &i) == 6 && (s & ~1) == 0) {
            PadMap *m = map_for(guid, !!raw);
            for (int n = 0; n < A_N; n++) if (!strcmp(a, action_id[n]) && k >= 0 && k != B_KEY && k <= B_HAT && i >= 0 && i < 256) m->b[n][s] = (Bind){k, i};
        } else if (sscanf(line, "%39s %d", a, &v) == 2)
            for (int n = 0; n < N_NUMBERS; n++) if (!strcmp(a, numbers[n].name) && v >= numbers[n].lo && v <= numbers[n].hi) *numbers[n].v = v;
    }
    fclose(f);
    if (set.smooth > 0 && set.smooth & (set.smooth - 1)) set.smooth = 4;
}
void settings_save(void) {
    char path[512], tmp[520];
    config_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    FILE *f = fopen(tmp, "w");
    if (!f) { perror(tmp); return; }
    fprintf(f, "spiel %016llx %d", (unsigned long long)rom_id(), set.source);
    for (int i = 0; i < DEVICES; i++) fprintf(f, " %d", set.off[i]);
    fprintf(f, "\n");
    for (int i = 0; i < n_others; i++) fprintf(f, "%s\n", others[i]);
    for (int n = 0; n < N_NUMBERS; n++)
        fprintf(f, "%s %d\n", numbers[n].name, *numbers[n].v);
    for (int a = 0; a < A_STICK; a++) fprintf(f, "taste2 %s %d %d\n", action_id[a], set.key2[a].kind, set.key2[a].id);
    if (*set.audio) fprintf(f, "audio %s\n", set.audio);
    if (*set.address) fprintf(f, "netz %s\n", set.address);
    if (*set.guid) fprintf(f, "controller %s\ncontrollername %s\n", set.guid, set.pad_name);
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) fprintf(f, "taste %s %d %d %d\n", action_id[a], s, set.key[a][s].kind, set.key[a][s].id);
    for (int m = 0; m < n_maps; m++) for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++)
        fprintf(f, "pad %s %d %s %d %d %d\n", maps[m].guid, maps[m].raw, action_id[a], s, maps[m].b[a][s].kind, maps[m].b[a][s].id);
    if (fclose(f) || file_replace(tmp, path)) perror(path);
}

/* -- Controller -------------------------------------------------------- */
static void pad_rest(Pad *p) {
    SDL_JoystickUpdate();
    for (int i = 0; i < 16; i++) p->rest[i] = p->gc ? (i < SDL_CONTROLLER_AXIS_MAX ? SDL_GameControllerGetAxis(p->gc, i) : 0) : i < SDL_JoystickNumAxes(p->j) ? SDL_JoystickGetAxis(p->j, i) : 0;
}
/* SDL meldet auf der Switch keinen Controller als angesteckt: alle acht Plaetze stehen von Anfang an bereit und werden hier geoeffnet */
void pads_start(void) {
#ifdef __SWITCH__
    for (int i = 0; i < SDL_NumJoysticks(); i++) { SDL_Event e = {0}; e.type = SDL_JOYDEVICEADDED; e.jdevice.which = i; pads_event(&e); }
    fprintf(stderr, "Controller: %d Plaetze\n", n_pads);
#endif
}
void pads_event(const SDL_Event *e) {
    if (e->type == SDL_JOYDEVICEADDED && n_pads < PADS) {
        Pad p = {0};
        int i = e->jdevice.which;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        for (int k = 0; k < n_pads; k++) if (pads[k].id == id) return;
        if (SDL_IsGameController(i) && (p.gc = SDL_GameControllerOpen(i))) p.j = SDL_GameControllerGetJoystick(p.gc);
        else p.j = SDL_JoystickOpen(i);
        if (!p.j) return;
        if (!p.gc && SDL_JoystickNumButtons(p.j) < 1) { SDL_JoystickClose(p.j); return; }
        char guid[40];
        SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(p.j), guid, sizeof guid);
        const char *n = p.gc ? SDL_GameControllerName(p.gc) : SDL_JoystickName(p.j);
        snprintf(p.name, sizeof p.name, "%s", n ? n : "Controller");
        p.id = SDL_JoystickInstanceID(p.j);
        p.map = map_for(guid, !p.gc);
        pads[n_pads] = p;
        pad_rest(&pads[n_pads++]);
    } else if (e->type == SDL_JOYDEVICEREMOVED) {
        for (int k = 0; k < n_pads; k++) if (pads[k].id == e->jdevice.which) {
            if (pads[k].gc) SDL_GameControllerClose(pads[k].gc); else SDL_JoystickClose(pads[k].j);
            memmove(pads + k, pads + k + 1, (--n_pads - k) * sizeof *pads);
            last_pad = 0;
            return;
        }
    }
}
static int bound(const Pad *p, Bind b) {
    if (b.kind == B_BUTTON) return p->gc ? b.id < SDL_CONTROLLER_BUTTON_MAX && SDL_GameControllerGetButton(p->gc, b.id) : SDL_JoystickGetButton(p->j, b.id);
    if (b.kind == B_HAT) { static const int m[4] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT}; return b.id / 4 < SDL_JoystickNumHats(p->j) && SDL_JoystickGetHat(p->j, b.id / 4) & m[b.id & 3]; }
    if (b.kind != B_AXIS) return 0;
    int n = b.id / 2, v = p->gc ? (n < SDL_CONTROLLER_AXIS_MAX ? SDL_GameControllerGetAxis(p->gc, n) : 0) : SDL_JoystickGetAxis(p->j, n);
    return b.id & 1 ? v < -13000 : v > 13000;
}
static int used(const Pad *p) { return set.source == SRC_ALL || (set.source == SRC_PAD && !strcmp(p->map->guid, set.guid)); }
Pad *pad_current(void) {
    if (set.source == SRC_PAD) for (int k = 0; k < n_pads; k++) if (used(&pads[k])) return &pads[k];
    return n_pads ? &pads[last_pad < n_pads ? last_pad : 0] : 0;
}
int pad_capture(Pad *p, Bind *out) {
    int nb = p->gc ? SDL_CONTROLLER_BUTTON_MAX : SDL_JoystickNumButtons(p->j), na = p->gc ? SDL_CONTROLLER_AXIS_MAX : SDL_JoystickNumAxes(p->j);
    for (int i = 0; i < nb; i++) if (bound(p, (Bind){B_BUTTON, i})) { *out = (Bind){B_BUTTON, i}; return 1; }
    if (!p->gc) for (int i = 0; i < SDL_JoystickNumHats(p->j) * 4; i++) if (bound(p, (Bind){B_HAT, i})) { *out = (Bind){B_HAT, i}; return 1; }
    for (int i = 0; i < na && i < 16; i++) {
        int v = p->gc ? SDL_GameControllerGetAxis(p->gc, i) : SDL_JoystickGetAxis(p->j, i);
        if (abs(v - p->rest[i]) > 18000 && abs(v) > 13000) { *out = (Bind){B_AXIS, i * 2 + (v < 0)}; return 1; }
    }
    return 0;
}
int pad_nav(void) {
    int v = 0;
    for (int k = 0; k < n_pads; k++) {          /* feste Bedienung, damit eine kaputte Belegung reparierbar bleibt */
        PadMap d = {.raw = !pads[k].gc};
        pad_default(&d);
        for (int i = 0; i < 4; i++) if (bound(&pads[k], d.b[i][0]) || bound(&pads[k], d.b[i][1])) v |= 1 << i;
#ifdef __SWITCH__
        enum { YES = SDL_CONTROLLER_BUTTON_B, NO = SDL_CONTROLLER_BUTTON_A };       /* nach Aufschrift, siehe pad_default */
#else
        enum { YES = SDL_CONTROLLER_BUTTON_A, NO = SDL_CONTROLLER_BUTTON_B };
#endif
        if (bound(&pads[k], (Bind){B_BUTTON, YES})) v |= 16;
        if (bound(&pads[k], (Bind){B_BUTTON, NO})) v |= 32;
        if (bound(&pads[k], d.b[A_MENU][0]) || bound(&pads[k], d.b[A_MENU][1])) v |= 64;
        if (v) last_pad = k;
    }
    return v;
}

/* -- Dauerfeuer --------------------------------------------------------- */
const int fire_rates[4] = {0, 5, 8, 12};
int fire_rate;
static u16 pulse(u16 keys, u16 bit, int rate) {
    static int held[2];
    int *h = &held[bit == 2];
    if (!(keys & bit) || rate <= 0) { *h = 0; return keys; }
    int period = 60 / rate < 2 ? 2 : 60 / rate;
    return (*h)++ % period < (period + 1) / 2 ? keys : keys & ~bit;      /* erster Druck sofort */
}

/* -- Wer steuert mit? --------------------------------------------------- */
const char *source_name(int source) {
    static const char *n[] = {"Tastatur + Controller", "Nur Tastatur", "Nur Controller"};
    return n[source % 3];
}
static int keyboard_used(void) {              /* fehlt der gewaehlte Controller, springt die Tastatur ein */
    if (set.source != SRC_PAD) return 1;
    for (int k = 0; k < n_pads; k++) if (used(&pads[k])) return 0;
    return 1;
}
/* Geraet 0 Tastatur, 1 zweite Belegung, ab 2 Controller. Das GBA hat nur einen Satz Tasten: alle Geraete steuern gemeinsam */
int device_on(int dev) {
    int pad = dev - 2;
    if (set.off[dev] || pad >= n_pads) return 0;
    return pad >= 0 ? used(&pads[pad]) : keyboard_used();
}

/* -- Spiel ------------------------------------------------------------- */
void input_key(const SDL_KeyboardEvent *k) {
    if (k->repeat) return;
    int on = k->type == SDL_KEYDOWN, s = k->keysym.scancode;
    down[s] = on;
    if (!on) return;
    if (device_on(1)) for (int a = 0; a < A_STICK; a++) if (set.key2[a].kind && set.key2[a].id == s) latched2 |= 1 << a;
    for (int a = 0; a < A_N; a++) for (int i = 0; i < 2; i++) if (set.key[a][i].kind && set.key[a][i].id == s && (a >= A_SAVE || device_on(0))) latched |= 1 << a;
}
void input_release(void) {
    memset(act_down, 0, sizeof act_down);
    memset(down, 0, sizeof down);
    input_keys = 0;
    latched = latched2 = 0;
    input_warp = 0;
    swallow = 1;
}
int input_poll(void) {
    u8 now[A_N] = {0};
    int any = 0, todo = DO_NOTHING;
    for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) if (set.key[a][s].kind && down[set.key[a][s].id] && (a >= A_SAVE || device_on(0))) now[a] = 1;
    if (device_on(1)) for (int a = 0; a < A_STICK; a++) if (set.key2[a].kind && down[set.key2[a].id]) now[a] = 1;
    for (int p = 0; p < n_pads; p++) if (set.source != SRC_KEYBOARD)
        for (int a = 0; a < A_N; a++) for (int s = 0; s < 2; s++) if ((device_on(2 + p) || a == A_MENU) && bound(&pads[p], pads[p].map->b[a][s])) last_pad = p, now[a] = 1;
    for (int a = 0; a < A_N; a++) any |= now[a];
    if (swallow) { if (any) return DO_NOTHING; swallow = 0; }
    for (int a = 0; a < A_N; a++) if ((latched | latched2) >> a & 1) now[a] = 1;     /* zwischen zwei Bildern nur kurz gedrueckt */
    latched = latched2 = 0;
#define PRESSED(a) (now[a] && !act_down[a])
    if (PRESSED(A_LOAD)) todo = DO_LOAD;
    if (PRESSED(A_SAVE)) todo = DO_SAVE;
    if (PRESSED(A_MENU)) todo = DO_MENU;
    input_warp = now[A_WARP];
    memcpy(act_down, now, sizeof act_down);
    u16 k = 0;
    for (int a = 0; a < A_STICK; a++) if (now[a]) k |= key_bit[a];
    int rate = set.autofire ? fire_rates[set.autofire] : fire_rate, quick = rate ? rate : fire_rates[2];
    int own_a = rate && set.autokeys != 1, own_b = rate && set.autokeys != 0;
    if (now[A_AUTO]) k |= 1;
    if (now[A_AUTOB]) k |= 2;
    k = pulse(k, 1, now[A_AUTO] ? quick : own_a ? rate : 0);
    k = pulse(k, 2, now[A_AUTOB] ? quick : own_b ? rate : 0);
    if ((k & 0x30) == 0x30) k &= ~0x30;       /* Gegenrichtungen zugleich gab es am Geraet nicht */
    if ((k & 0xC0) == 0xC0) k &= ~0xC0;
    input_keys = k;
    return todo;
}

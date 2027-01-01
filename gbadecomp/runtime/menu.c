/* Startmenue und Einstellungen (F12), aus amiga-decomp uebernommen */
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "font.h"
#include "profile.h"
#include "pack.h"
#include "video.h"
#include "net.h"
#include "link.h"
#include "mods.h"
#include "perf.h"
#include "record.h"
#include "recomp.h"
#include "film.h"
#include "gpu.h"
#include "depth.h"
#include "cube.h"

int menu_open, audio_ok, starting;
static SDL_Texture *font;
enum { PAGE_MAIN, PAGE_KEYS, PAGE_PAD, PAGE_KEYS2, PAGE_WHO, PAGE_START, PAGE_NET, PAGE_LOBBY, PAGE_MODS, PAGE_SAVES, PAGE_LINK, PAGE_REC };
static int page, sel, slot, capture, nav_old, wait_release;
static u32 nav_next, capture_end;
static float row_y[48], row_h, box_x, box_w, slot_x[2];
static char note[160];
static int gx, gy;                           /* letzte Lage des Mauszeigers auf dem Bildschirm */

/* -- Schrift ----------------------------------------------------------- */
void ui_init(SDL_Renderer *r) {
    static u32 px[FONT_N * FONT_H][FONT_W];
    for (int i = 0; i < FONT_N * FONT_H * FONT_W; i++) px[0][i] = (u32)((font_bits[i / 2] >> (i & 1 ? 0 : 4) & 15) * 17) << 24 | 0xFFFFFF;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    font = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, FONT_W, FONT_N * FONT_H);
    SDL_UpdateTexture(font, 0, px, FONT_W * 4);
    SDL_SetTextureBlendMode(font, SDL_BLENDMODE_BLEND);
}
static int glyph(const char **s) {
    const u8 *p = (const u8 *)*s;
    int c = *p++;
    if (c >= 0xE0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xC0 && p[0]) { c = (c & 31) << 6 | (p[0] & 63); p++; }
    *s = (const char *)p;
    for (int i = 0; i < FONT_N; i++) if (font_chars[i] == c) return i;
    return '?' - 32;
}
int ui_columns(const char *s) { int n = 0; while (*s) glyph(&s), n++; return n; }
static void letters(SDL_Renderer *r, float x, float y, float k, const char *s) {
    for (; *s; x += FONT_W * k) {
        SDL_Rect a = {0, glyph(&s) * FONT_H, FONT_W, FONT_H};
        SDL_FRect b = {x, y, FONT_W * k, FONT_H * k};
        SDL_RenderCopyF(r, font, &a, &b);
    }
}
#ifdef HANDHELD
/* Jeder Buchstabe kostet dort ueber 30 Mikrosekunden, eine Hinweiszeile 3 ms je Bild. Deshalb steht jede Zeile fertig in einer Textur */
static SDL_Texture *ready_text(SDL_Renderer *r, float k, const char *s, int w, int h) {
    static struct { char s[200]; float k; SDL_Texture *t; u32 used; } keep[96];
    static u32 now;
    int old = 0;
    if (strlen(s) >= sizeof keep->s) return 0;
    now++;
    for (int i = 0; i < 96; i++) {
        if (keep[i].t && keep[i].k == k && !strcmp(keep[i].s, s)) { keep[i].used = now; return keep[i].t; }
        if (keep[i].used < keep[old].used) old = i;
    }
    if (keep[old].t) SDL_DestroyTexture(keep[old].t);
    SDL_Texture *t = keep[old].t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!t) return 0;
    if (SDL_SetRenderTarget(r, t)) { SDL_DestroyTexture(t); keep[old].t = 0; return 0; }
    SDL_SetRenderDrawColor(r, 255, 255, 255, 0);
    SDL_RenderClear(r);
    SDL_SetTextureColorMod(font, 255, 255, 255);
    letters(r, 0, 0, k, s);
    SDL_SetRenderTarget(r, 0);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    strcpy(keep[old].s, s); keep[old].k = k; keep[old].used = now;
    return t;
}
#endif
void ui_text(SDL_Renderer *r, float x, float y, float k, u32 color, const char *s) {
#ifdef HANDHELD
    int w = (int)(ui_columns(s) * FONT_W * k + 1), h = (int)(FONT_H * k + 1);
    SDL_Texture *t = *s ? ready_text(r, k, s, w, h) : 0;
    if (t) {
        SDL_SetTextureColorMod(t, color >> 16, color >> 8, color);
        SDL_FRect to = {(int)x, (int)y, w, h};
        SDL_RenderCopyF(r, t, 0, &to);
        return;
    }
#endif
    SDL_SetTextureColorMod(font, color >> 16, color >> 8, color);
    letters(r, x, y, k, s);
}
static void fill(SDL_Renderer *r, float x, float y, float w, float h, u32 argb) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, argb >> 16, argb >> 8, argb, argb >> 24);
    SDL_FRect f = {x, y, w, h};
    SDL_RenderFillRectF(r, &f);
}
void ui_banner(SDL_Renderer *r, const char *s) {
    int w, h;
    SDL_GetRendererOutputSize(r, &w, &h);
    float k = h / 28.0f / FONT_H, tw = ui_columns(s) * FONT_W * k;
    if (tw > w * 0.96f) k *= w * 0.96f / tw, tw = w * 0.96f;
    fill(r, 0, h - FONT_H * k * 1.5f, w, FONT_H * k * 1.5f, 0xD0101018);
    ui_text(r, (w - tw) / 2, h - FONT_H * k * 1.25f, k, 0xFFFFFF, s);
}

/* -- Inhalt ------------------------------------------------------------ */
enum { M_RESUME, M_H1, M_FULL, M_VSYNC, M_ASPECT, M_INTEGER, M_HD, M_SMOOTH, M_BLEND, M_LCD, M_RASTER, M_DEPTH, M_CUBE, M_VIEW, M_LIGHT, M_PERF, M_H2, M_VOLUME, M_AUDIO, M_TONE,
       M_H3, M_SOURCE, M_WHO, M_KEYS, M_KEYS2, M_PAD, M_AUTO, M_AUTOKEYS, M_H4, M_SLOT, M_SAVE, M_LOAD, M_LINK, M_RESTART, M_REC, M_START, M_LEARN, M_TITLE, M_QUIT, M_N };
enum { S_CONTINUE, S_PLAY, S_LOAD, S_SAVES, S_REC, S_MODS, S_NET, S_SETUP, S_QUIT, S_N };
#define GAMES 4
enum { N_HOST, N_JOIN, N_GAME, N_BACK = N_GAME + GAMES, N_N };
enum { L_ADDRESS, L_PLAYERS, L_FROM, L_TURNS, L_START, L_LEAVE, L_N };
enum { K_HOST, K_JOIN, K_GAME, K_LEAVE = K_GAME + GAMES, K_BACK, K_N };
static LinkGame cables[GAMES];
static int n_cables;
enum { RECS = 12, R_MODE = 0, R_FILE, R_BACK = R_FILE + RECS, R_N };
static RecFile recs[RECS];
static int n_recs, any_recs, rec_do, rec_ask, rec_pick;      /* rec_do: was Enter mit einer Aufzeichnung macht */
enum { REC_PLAY, REC_FILM, REC_EXPORT, REC_DROP, REC_DOES };
const char *menu_replay(void) { return recs[rec_pick].path; }
enum { V_EXPORT, V_IMPORT, V_BACK, V_N };
static char found[16][256];
static int n_found, found_at, mods_changed;
static NetGame games[GAMES];
static int n_games, typing, can_continue, from = -1;
const int turn_times[5] = {0, 15, 30, 60, 120};
int menu_from(void) { return from; }
static const char *label[M_N] = {"Weiterspielen", "Bild", "Vollbild", "VSync", "Seitenverhältnis", "Nur ganze Vielfache", "Auflösung", "Kanten glätten", "Farbverläufe glätten", "Blasse LCD-Farben", "Bildpunktraster", "2.5D", "3D-Modus", "3D-Blick", "Licht",
    "Leistungsanzeige", "Ton", "Lautstärke", "Ausgabegerät", "Testton abspielen", "Steuerung", "Eingabe", "Geräte ein und aus", "Tastatur belegen", "Zweite Tastaturbelegung", "Controller belegen", "Dauerfeuer", "Dauerfeuer-Tasten",
    "Spiel", "Speicherplatz", "Stand speichern", "Stand laden", "Linkkabel", "Neu starten", "Bewegungen aufzeichnen", "Startmenü beim Start", "Weiterlernen", "Zum Startmenü", "Beenden"};
static int playing(void) { return net_state == NET_PLAYING; }
static int wide_page(void) { return page < PAGE_START; }
static int header(int i) { return page == PAGE_LOBBY ? i < L_FROM : page == PAGE_MAIN && (i == M_H1 || i == M_H2 || i == M_H3 || i == M_H4); }
static int hidden(int i) {
    if (page == PAGE_START) return i == S_REC ? !any_recs : i == S_CONTINUE && !can_continue;
    if (page == PAGE_SAVES) return i == V_IMPORT && !n_found;
    if (page == PAGE_REC) return i >= R_FILE + n_recs && i < R_BACK;
    if (page == PAGE_LINK) return i == K_BACK ? 0 : link_state ? i != K_LEAVE : i == K_LEAVE || (i >= K_GAME && i >= K_GAME + n_cables);
    if (page == PAGE_NET) return i >= N_GAME + n_games && i < N_BACK;
    if (page == PAGE_LOBBY) return i >= L_FROM && i <= L_START && net_state != NET_HOSTING;
    if (page != PAGE_MAIN) return 0;
#if defined(NO_LEARN) && !defined(HANDHELD)
    if (i == M_LEARN) return 1;
#endif
#ifdef __SWITCH__
    if (i == M_FULL || i == M_VSYNC) return 1;
#endif
#ifdef HANDHELD
    if (i == M_FULL || i == M_VSYNC || i == M_AUDIO || i == M_KEYS2 || i == M_HD || (i == M_SMOOTH && !gpu_on) || i == M_BLEND || i == M_RASTER) return 1;       /* siehe saved_view */
#endif
    if ((i == M_DEPTH && !depth_ready) || (i == M_LIGHT && !depth && !cube) || (i == M_CUBE && !(cube_mod && cube_ready)) || (i == M_VIEW && !cube)) return 1;
    if (i == M_AUTOKEYS && !set.autofire) return 1;
    if (link_state && (i == M_SAVE || i == M_LOAD || i == M_SLOT)) return 1;                 /* die anderen koennen nicht mit zurueck */
    if (play_on() && (i == M_SLOT || i == M_SAVE || i == M_LOAD || i == M_REC || i == M_LINK)) return 1;       /* die Wiedergabe gibt alles vor */
    if (starting) return i == M_H4 || (i >= M_SLOT && i != M_REC && i != M_START && i != M_LEARN);
    return playing() && (i == M_SLOT || i == M_SAVE || i == M_LOAD || i == M_LINK || (i == M_RESTART && net_seat));
}
static int actions(void) { return page == PAGE_KEYS2 ? A_STICK : page == PAGE_WHO ? DEVICES : A_N; }      /* Zeilen vor "Standard" und "Zurueck" */
static int rows(void) { return page == PAGE_REC ? R_N : page == PAGE_LINK ? K_N : page == PAGE_MODS ? n_mods + 1 : page == PAGE_SAVES ? V_N : page == PAGE_START ? S_N : page == PAGE_NET ? N_N : page == PAGE_LOBBY ? L_N : page == PAGE_MAIN ? M_N : actions() + 2; }
static void value(int i, char *o, int n) {
    static const char *aspect[] = {"Original (3:2)", "4:3", "16:9", "Fenster füllen"};
    static const char *autokeys[] = {"A", "B", "A und B"};
    const char *yes = "An", *no = "Aus";
    *o = 0;
    if (page == PAGE_REC) { if (i == R_MODE) snprintf(o, n, "%s", ((const char *[]){"abspielen", "als MP4", "exportieren", "löschen"})[rec_do]); else if (i < R_BACK) { rec_clock(recs[i - R_FILE].frames, o, n - 5); strcat(o, " min"); } return; }
    if (page == PAGE_START) { if (i == S_CONTINUE) state_label(0, o, n); if (i == S_LOAD) state_label(set.slot, o, n); if (i == S_MODS && mods_active()) snprintf(o, n, "%d an", mods_active()); return; }
    if (page == PAGE_MODS) { if (i < n_mods) snprintf(o, n, "%s", mods[i].problem ? "passt nicht" : mods[i].on ? yes : no); return; }
    if (page == PAGE_SAVES) {
        if (i == V_IMPORT) {                                       /* vom Namen nur das Datum */
            const char *d = strstr(found[found_at], "_Spielstaende");
            int j, mo, t, h, min;
            if (d && sscanf(d, "_Spielstaende_%4d-%2d-%2d_%2d%2d", &j, &mo, &t, &h, &min) == 5) snprintf(o, n, "Datei vom %02d.%02d.%02d %02d:%02d", t, mo, j % 100, h, min);
            else snprintf(o, n, "%s", found[found_at]);
        }
        return;
    }
    if (page == PAGE_LINK) {
        if (i == K_HOST) snprintf(o, n, "für %d GBAs", link_wanted);
        else if (i == K_JOIN) { if (typing) snprintf(o, n, "%s_", set.address); else snprintf(o, n, "%s", *set.address ? set.address : "Adresse eingeben"); }
        else if (i >= K_GAME && i < K_LEAVE) snprintf(o, n, "%s (%s)", cables[i - K_GAME].title, cables[i - K_GAME].address);
        else if (i == K_LEAVE) { if (link_state == LINK_ON) snprintf(o, n, "GBA %d von %d", link_id + 1, link_players); else if (link_state == LINK_WAITING) net_addresses(o, n); else snprintf(o, n, "verbinde ..."); }
        return;
    }
    if (page == PAGE_NET) {
        if (i == N_JOIN) { if (typing) snprintf(o, n, "%s_", set.address); else snprintf(o, n, "%s", *set.address ? set.address : "Adresse eingeben"); }
        else if (i >= N_GAME && i < N_BACK) { NetGame *g = &games[i - N_GAME]; if (g->fits) snprintf(o, n, "%s, %d Spieler", g->address, g->players); else snprintf(o, n, "%s (andere Fassung)", g->address); }
        return;
    }
    if (page == PAGE_LOBBY) {
        if (i == L_ADDRESS && net_state == NET_HOSTING) net_addresses(o, n);
        else if (i == L_ADDRESS) snprintf(o, n, "%s", set.address);
        else if (i == L_PLAYERS) { if (net_state == NET_JOINING) snprintf(o, n, "verbinde ..."); else snprintf(o, n, "%d von %d", net_players(), NET_MAX); }
        else if (i == L_FROM) { if (from < 0) snprintf(o, n, "von vorn"); else if (!from) snprintf(o, n, "Weitermachen"); else state_label(from, o, n); }
        else if (i == L_TURNS) { if (set.turns) snprintf(o, n, "reihum, je %d s", turn_times[set.turns]); else snprintf(o, n, "alle zugleich"); }
        return;
    }
    switch (i) {
    case M_LEARN: snprintf(o, n, "%s", set.learn ? yes : no); break;
    case M_PERF: snprintf(o, n, "%s", perf_names[perf]); break;
    case M_REC: if (rec_on()) { char t[20]; rec_clock(rec_now(), t, sizeof t); snprintf(o, n, "An, läuft: %s", t); } else snprintf(o, n, "%s", rec_auto ? yes : no); break;
    case M_START: snprintf(o, n, "%s", set.start ? yes : no); break;
    case M_VSYNC: snprintf(o, n, "%s", set.vsync ? yes : no); break;
    case M_FULL: snprintf(o, n, "%s", set.fullscreen ? yes : no); break;
    case M_ASPECT: snprintf(o, n, "%s", aspect[set.aspect]); break;
    case M_INTEGER: snprintf(o, n, "%s", set.integer ? yes : no); break;
    case M_HD: snprintf(o, n, pack_scale ? "%dx (Grafikpaket)" : "%dx", pack_scale ? pack_scale : hd); break;
    case M_SMOOTH: if (gpu_on) snprintf(o, n, "%s", set.gpu ? yes : no); else if (smooth) snprintf(o, n, "%dx", smooth); else snprintf(o, n, "%s", no); break;
    case M_BLEND: snprintf(o, n, "%s", blend ? yes : no); break;
    case M_LCD: snprintf(o, n, "%s", lcd ? yes : no); break;
    case M_RASTER: snprintf(o, n, "%s", raster ? yes : no); break;
    case M_DEPTH: { static const char *const s[DEPTH_N] = {"Aus", "Leicht", "Mittel", "Stark"}; snprintf(o, n, "%s", s[depth]); break; }
    case M_CUBE: { static const char *const s[CUBE_N] = {"Aus", "Flach", "Normal", "Tief"}; snprintf(o, n, "%s", s[cube]); break; }
    case M_VIEW: { static const char *const s[VIEW_N] = {"Schräg", "Von vorn", "Von der Seite", "Von oben"}; snprintf(o, n, "%s", s[set.cube_view]); break; }
    case M_LIGHT: { static const char *const s[LIGHT_N] = {"Aus", "Sonne", "Tageslauf", "Laterne"}; snprintf(o, n, "%s", s[light]); break; }
    case M_VOLUME: snprintf(o, n, "%d %%", set.volume); break;
    case M_AUDIO: snprintf(o, n, "%s%s", *set.audio ? set.audio : "Standard", audio_ok ? "" : " (Fehler!)"); break;
    case M_SOURCE: {
        int there = 0;
        for (int k = 0; k < n_pads; k++) there |= !strcmp(pads[k].map->guid, set.guid);
        if (set.source == SRC_ALL) snprintf(o, n, n_pads ? "Tastatur + Controller" : "Tastatur");
        else if (set.source != SRC_PAD) snprintf(o, n, "%s", source_name(set.source));
        else snprintf(o, n, "%s%s", set.pad_name, there ? "" : " (fehlt)");
        break; }
    case M_PAD: snprintf(o, n, "%s", pad_current() ? pad_current()->name : "keiner angeschlossen"); break;
    case M_AUTO: if (set.autofire) snprintf(o, n, "%d Schuss/s", fire_rates[set.autofire]); else snprintf(o, n, "%s", no); break;
    case M_AUTOKEYS: snprintf(o, n, "%s", autokeys[set.autokeys]); break;
    case M_SLOT: state_label(set.slot, o, n); break;
    case M_LINK: if (link_state == LINK_ON) snprintf(o, n, "GBA %d von %d", link_id + 1, link_players); else snprintf(o, n, "%s", link_state ? "wartet ..." : "nicht eingesteckt"); break;
    case M_WHO: snprintf(o, n, "%d Controller", n_pads); break;
    }
}
static void step_source(int d) {
    int guids[PADS], n = 0, cur = set.source;
    for (int k = 0; k < n_pads; k++) {
        int seen = 0;
        for (int i = 0; i < n; i++) seen |= !strcmp(pads[guids[i]].map->guid, pads[k].map->guid);
        if (!seen) guids[n++] = k;
    }
    if (set.source == SRC_PAD) { cur = 0; for (int i = 0; i < n; i++) if (!strcmp(pads[guids[i]].map->guid, set.guid)) cur = 2 + i; }
    cur = (cur + d + 2 + n) % (2 + n);
    set.source = cur < 2 ? cur : SRC_PAD;
    if (cur >= 2) { snprintf(set.guid, sizeof set.guid, "%s", pads[guids[cur - 2]].map->guid); snprintf(set.pad_name, sizeof set.pad_name, "%s", pads[guids[cur - 2]].name); }
}
static void step_audio(int d) {
    int n = SDL_GetNumAudioDevices(0), cur = 0;
    for (int i = 0; i < n; i++) if (!strcmp(SDL_GetAudioDeviceName(i, 0), set.audio)) cur = i + 1;
    cur = (cur + d + n + 1) % (n + 1);
    snprintf(set.audio, sizeof set.audio, "%s", cur ? SDL_GetAudioDeviceName(cur - 1, 0) : "");
}
static int toggle_mod(int i) {
    mods_toggle(i);
    mods_changed = 1;
    snprintf(note, sizeof note, "%s", mods[i].problem ? mods[i].problem : *mods[i].info ? mods[i].info : "Gilt nach „Zurück“.");
    return DO_NOTHING;
}
static void cube_off(int when) {              /* 2.5D und 3D gehen nicht zugleich */
#ifndef NO_CUBE
    if (when && cube) cube = set.cube = 0;
#endif
    (void)when;
}
static int change(int i, int d) {
    if (page == PAGE_REC) { if (i == R_MODE) {
            rec_do = (rec_do + d + REC_DOES) % REC_DOES;
#if defined(HANDHELD) || defined(__SWITCH__)
            if (rec_do == REC_FILM) rec_do += d;               /* geht nur am PC */
#endif
        }
        rec_ask = 0; return DO_NOTHING; }
    if (page == PAGE_MODS) return i < n_mods ? toggle_mod(i) : DO_NOTHING;
    if (page == PAGE_SAVES) { if (i == V_IMPORT && n_found) found_at = (found_at + d + n_found) % n_found; return DO_NOTHING; }
    if (page == PAGE_START) { if (i == S_LOAD) set.slot = (set.slot - 1 + d + SLOTS) % SLOTS + 1; return DO_NOTHING; }
    if (page == PAGE_LINK) { if (i == K_HOST) link_wanted = (link_wanted - 2 + d + 3) % 3 + 2; return DO_NOTHING; }
    if (page == PAGE_LOBBY) {
        if (i == L_FROM) do from = (from + 1 + d + SLOTS + 2) % (SLOTS + 2) - 1; while (from >= 0 && !state_exists(from));
        if (i == L_TURNS) set.turns = (set.turns + d + 5) % 5;
        return DO_NOTHING;
    }
    if (page != PAGE_MAIN) return DO_NOTHING;
    switch (i) {
    case M_PERF: perf = (perf + d + 3) % 3; set.perf = perf; return DO_NOTHING;
    case M_REC:
        rec_auto ^= 1; set.record = rec_auto;
        menu_note(rec_auto ? "Kleine Datei mit allen Eingaben; ansehen: Startmenü, Aufzeichnungen." : "");
        return DO_NOTHING;
    case M_START: set.start ^= 1; return DO_NOTHING;
    case M_LEARN:
        set.learn ^= 1;
#ifdef HANDHELD
        jit_on = set.learn;
        menu_note(set.learn ? "Neues wird beim Spielen sofort übersetzt." : "Neues bleibt beim langsamen Interpreter.");
#else
        menu_note("Gilt ab dem nächsten Start.");
#endif
        return DO_NOTHING;
    case M_VSYNC: set.vsync ^= 1; break;
    case M_FULL: set.fullscreen ^= 1; return DO_WINDOW;
    case M_ASPECT: set.aspect = (set.aspect + d + ASPECT_N) % ASPECT_N; return DO_NOTHING;
    case M_INTEGER: set.integer ^= 1; return DO_NOTHING;
    case M_VOLUME: set.volume += d * 10; set.volume = set.volume < 0 ? 0 : set.volume > 100 ? 100 : set.volume; return DO_TONE;
    case M_AUDIO: step_audio(d); return DO_AUDIO;
    case M_SOURCE: step_source(d); return DO_NOTHING;
    case M_AUTO: set.autofire = (set.autofire + d + 4) % 4; return DO_NOTHING;
    case M_AUTOKEYS: set.autokeys = (set.autokeys + d + 3) % 3; return DO_NOTHING;
    case M_SLOT: set.slot = (set.slot - 1 + d + SLOTS) % SLOTS + 1; return DO_NOTHING;
    case M_BLEND: blend ^= 1; if (blend && hd < 2) hd = 4; break;
    case M_LCD: lcd ^= 1; break;
    case M_RASTER: raster ^= 1; if (raster && hd < 3) hd = 4; break;
#ifndef HANDHELD
    case M_DEPTH:
        if (!depth && set.light < 0) light = LIGHT_SUN;
        depth = (depth + d + DEPTH_N) % DEPTH_N;
        if (depth) menu_note("Rechte Maustaste ziehen oder rechter Stick: Blickwinkel.");
        cube_off(depth);
        set.depth = depth; set.light = light; return DO_NOTHING;
#ifndef NO_CUBE
    case M_CUBE:
        if (!cube && set.light < 0) light = LIGHT_SUN;
        cube = (cube + d + CUBE_N) % CUBE_N;
        if (cube) { depth = set.depth = 0; menu_note("Rechte Maustaste oder rechter Stick: drehen. Mausrad: näher."); }
        set.cube = cube; set.light = light; return DO_NOTHING;
    case M_VIEW: set.cube_view = (set.cube_view + d + VIEW_N) % VIEW_N; cube_view(set.cube_view); return DO_NOTHING;
#endif
    case M_LIGHT: set.light = light = (light + d + LIGHT_N) % LIGHT_N; return DO_NOTHING;
#endif
    case M_SMOOTH: {
        if (gpu_on) { set.gpu ^= 1; return DO_NOTHING; }
        static const int steps[5] = {0, 2, 4, 8, 16};
        int k = 0;
        while (k < 4 && steps[k] < smooth) k++;
        smooth = steps[(k + d + 5) % 5];
        if (smooth && hd < 2) hd = 4;
        break; }
    case M_HD:
        if (pack_scale) { snprintf(note, sizeof note, "Das Grafikpaket legt die Auflösung fest."); return DO_NOTHING; }
        hd = (hd - 1 + d + 8) % 8 + 1;
        if (hd < 2) smooth = blend = raster = 0;
        break;
    default: return DO_NOTHING;
    }
    set.scale = hd; set.smooth = smooth; set.lcd = lcd; set.raster = raster; set.blend = blend;
    return DO_NOTHING;
}
static void open_page(int p) {
    page = p; sel = 0; slot = 0; capture = 0; typing = 0;
    while (header(sel) || hidden(sel)) sel++;
}
void menu_note(const char *s) { snprintf(note, sizeof note, "%s", s); }
void menu_start(void) { menu_open = starting = 1; can_continue = state_exists(0); any_recs = rec_list(0, 0); open_page(PAGE_START); *note = 0; nav_old = ~0; wait_release = 0; SDL_GetGlobalMouseState(&gx, &gy); }
static void join(const char *address) {
    if (address != set.address) snprintf(set.address, sizeof set.address, "%s", address);
    settings_save();
    if (page == PAGE_LINK) { link_search_end(); link_join(set.address); sel = K_LEAVE; return; }
    if (net_join(set.address)) open_page(PAGE_LOBBY);
}
void menu_show(void) { menu_open = 1; open_page(PAGE_MAIN); *note = 0; nav_old = ~0; wait_release = 0; SDL_GetGlobalMouseState(&gx, &gy); }
static int back(void) {
    settings_save();
    if (page == PAGE_START) return DO_NOTHING;
    if (page == PAGE_MODS) { open_page(PAGE_START); sel = S_MODS; return mods_changed ? DO_RELOAD : DO_NOTHING; }
    if (page == PAGE_SAVES) { open_page(PAGE_START); sel = S_SAVES; return DO_NOTHING; }
    if (page == PAGE_REC) { any_recs = n_recs > 0; open_page(PAGE_START); sel = any_recs ? S_REC : S_SAVES; return DO_NOTHING; }
    if (page == PAGE_NET) { net_search_end(); open_page(PAGE_START); sel = S_NET; return DO_NOTHING; }
    if (page == PAGE_LINK) { link_search_end(); open_page(PAGE_MAIN); sel = M_LINK; return DO_NOTHING; }
    if (page == PAGE_LOBBY) { net_leave(); open_page(PAGE_NET); return DO_NOTHING; }
    if (page == PAGE_MAIN && starting) { open_page(PAGE_START); sel = S_SETUP; return DO_NOTHING; }
    if (page == PAGE_MAIN) return DO_CLOSE;
    int p = page;
    open_page(PAGE_MAIN);
    sel = p == PAGE_KEYS ? M_KEYS : p == PAGE_KEYS2 ? M_KEYS2 : p == PAGE_WHO ? M_WHO : M_PAD;
    return DO_NOTHING;
}
static Bind (*table(void))[2] { return page == PAGE_KEYS ? set.key : pad_current() ? pad_current()->map->b : 0; }
static void step_who(int dev) { set.off[dev] ^= 1; }
/* belegte Taste oder Knopf in Zeile i, Spalte s */
static Bind *bind_at(int i, int s) { return page == PAGE_KEYS2 ? s ? 0 : &set.key2[i] : table() ? &table()[i][s] : 0; }
static void mods_page(void) { open_page(PAGE_MODS); *note = 0; }
static void rec_page(void) { n_recs = rec_list(recs, RECS); rec_do = rec_ask = 0; open_page(PAGE_REC); sel = n_recs ? R_FILE : R_BACK; }
static void saves_page(void) { n_found = saves_find(found, 16); found_at = 0; open_page(PAGE_SAVES); can_continue = state_exists(0); }
/* Datei ins Fenster gezogen: Spielstaende oder ein Mod. Liefert DO_RELOAD, wenn das Spiel neu geladen werden muss */
int menu_drop(const char *path) {
    char what[120], text[200];
    if (!starting) return DO_NOTHING;
    size_t len = strlen(path);
    if (len > 9 && !strcmp(path + len - 9, ".aufnahme")) {
        const char *err = rec_import(path);
        any_recs = rec_list(0, 0);
        if (!err) rec_page();
        menu_note(err ? err : "Aufzeichnung übernommen.");
        return DO_NOTHING;
    }
    if (is_saves(path)) {
        const char *err = saves_import(path, what, sizeof what);
        saves_page();
        sel = V_BACK;
        snprintf(text, sizeof text, err ? "%s" : "Eingespielt: %s", err ? err : what);
    } else {
        const char *err = mod_install(path, what, sizeof what);
        mods_page();
        if (!err) mods_changed = 1;
        snprintf(text, sizeof text, err ? "%s" : "Eingeschaltet: %s", err ? err : what);
    }
    menu_note(text);
    return DO_NOTHING;
}
static int enter(void) {
    if (page == PAGE_START) switch (sel) {
    case S_CONTINUE: settings_save(); return DO_CONTINUE;
    case S_PLAY: settings_save(); return DO_PLAY;
    case S_LOAD: settings_save(); return DO_LOAD;
    case S_SAVES: saves_page(); return DO_NOTHING;
    case S_REC: rec_page(); return DO_NOTHING;
    case S_MODS: mods_page(); return DO_NOTHING;
    case S_NET: n_games = 0; from = -1; open_page(PAGE_NET); return DO_NOTHING;
    case S_SETUP: open_page(PAGE_MAIN); return DO_NOTHING;
    default: settings_save(); return DO_QUIT;
    }
    if (page == PAGE_MODS) return sel < n_mods ? toggle_mod(sel) : back();
    if (page == PAGE_REC) {
        if (sel == R_BACK) return back();
        if (sel == R_MODE) return change(sel, 1);
        rec_pick = sel - R_FILE;
        if (rec_do == REC_PLAY) { settings_save(); return DO_REPLAY; }
        if (rec_do == REC_EXPORT || rec_do == REC_FILM) {
            char name[200], text[300];
            const char *err = 0;
            if (rec_do == REC_EXPORT) err = rec_export(recs[rec_pick].path, name, sizeof name);
            else if (film_busy()) err = "Es entsteht schon ein Film, bitte warten.";
            else if (!film_start(recs[rec_pick].path, name, sizeof name)) err = "Film ging nicht.";
            if (err) snprintf(text, sizeof text, "%s", err); else snprintf(text, sizeof text, rec_do == REC_FILM ? "Film entsteht: %.150s" : "Liegt in %.150s", name);
            menu_note(text);
            return DO_NOTHING;
        }
        if (rec_ask != sel) { rec_ask = sel; menu_note("Noch einmal, dann wird diese Aufzeichnung gelöscht."); return DO_NOTHING; }
        remove(recs[rec_pick].path);
        rec_page();
        rec_do = n_recs ? REC_DROP : REC_PLAY;
        return DO_NOTHING;
    }
    if (page == PAGE_SAVES) {
        char path[1000], text[200];
        if (sel == V_BACK) return back();
        saves_default_path(path, sizeof path);
        if (sel == V_EXPORT) {
            const char *err = saves_export(path);
            saves_page();
            if (err) menu_note(err); else { *strrchr(path, '/') = 0; snprintf(text, sizeof text, "ZIP liegt im Ordner %.150s", strrchr(path, '/') ? strrchr(path, '/') + 1 : path); menu_note(text); }
        } else { strcpy(strrchr(path, '/') + 1, found[found_at]); menu_drop(path); }
        return DO_NOTHING;
    }
    if (page == PAGE_NET) {
        if (sel == N_HOST) { net_search_end(); if (net_host()) open_page(PAGE_LOBBY); }
        else if (sel == N_JOIN) { typing = 1; SDL_StartTextInput(); }
        else if (sel == N_BACK) return back();
        else if (games[sel - N_GAME].fits) join(games[sel - N_GAME].address);
        else menu_note("Alle brauchen dasselbe Modul und dieselbe gbadecomp-Version.");
        return DO_NOTHING;
    }
    if (page == PAGE_LINK) {
        if (sel == K_HOST) { link_search_end(); if (link_host(link_wanted)) sel = K_LEAVE; }
        else if (sel == K_JOIN) { typing = 1; SDL_StartTextInput(); }
        else if (sel == K_LEAVE) { link_leave(); menu_note("Das Kabel ist gezogen."); sel = K_HOST; }
        else if (sel == K_BACK) return back();
        else join(cables[sel - K_GAME].address);
        return DO_NOTHING;
    }
    if (page == PAGE_LOBBY) {
        if (sel == L_LEAVE) return back();
        if (sel == L_FROM || sel == L_TURNS) return change(sel, 1);
        if (net_players() < 2) { menu_note("Noch ist niemand beigetreten."); return DO_NOTHING; }
        settings_save();
        return DO_NET;
    }
    if (page != PAGE_MAIN) {
        if (sel == actions()) {
            if (page == PAGE_WHO) memset(set.off, 0, sizeof set.off);
            else if (page == PAGE_KEYS2) keys2_default();
            else if (page == PAGE_KEYS) keys_default(); else if (pad_current()) pad_default(pad_current()->map);
            snprintf(note, sizeof note, "Standardbelegung wiederhergestellt.");
        } else if (sel == actions() + 1) return back();
        else if (page == PAGE_WHO) step_who(sel);
        else if (bind_at(sel, slot)) { capture = 1; wait_release = 1; capture_end = SDL_GetTicks() + 8000; }
        return DO_NOTHING;
    }
    switch (sel) {
    case M_RESUME: return back();
    case M_KEYS: open_page(PAGE_KEYS); return DO_NOTHING;
    case M_KEYS2: open_page(PAGE_KEYS2); return DO_NOTHING;
    case M_WHO: open_page(PAGE_WHO); return DO_NOTHING;
    case M_PAD: if (pad_current()) open_page(PAGE_PAD); else snprintf(note, sizeof note, "Kein Controller gefunden. Einstecken genügt, kein Neustart nötig."); return DO_NOTHING;
    case M_TONE: return DO_TONE;
    case M_LINK: n_cables = 0; open_page(PAGE_LINK); return DO_NOTHING;
    case M_SAVE: settings_save(); return DO_SAVE;
    case M_LOAD: settings_save(); return DO_LOAD;
    case M_RESTART: settings_save(); return DO_RESTART;
    case M_TITLE: settings_save(); return DO_TITLE;
    case M_QUIT: settings_save(); return DO_QUIT;
    }
    return change(sel, 1);
}
static int nav(int v) {
    *note = 0;
    if (v & 3) { int d = v & 1 ? -1 : 1, n = rows(); do sel = (sel + d + n) % n; while (header(sel) || hidden(sel)); }
    if (v & 12) { if (page == PAGE_MAIN || page >= PAGE_START) return change(sel, v & 4 ? -1 : 1); if (page == PAGE_WHO) { if (sel < DEVICES) step_who(sel); } else if (page != PAGE_KEYS2) slot ^= 1; }
    if (v & 16) return enter();
    if (v & 32) return back();
    return DO_NOTHING;
}
static int hit(int x, int y) {
    if (x < box_x || x > box_x + box_w) return -1;
    for (int i = 0; i < rows(); i++) if (y >= row_y[i] && y < row_y[i] + row_h && !header(i) && !hidden(i)) return i;
    return -1;
}
int menu_event(const SDL_Event *e) {
    if (typing) {
        size_t n = strlen(set.address);
        if (e->type == SDL_TEXTINPUT) for (const char *c = e->text.text; *c; c++) { if (n + 1 < sizeof set.address && (*c == '.' || *c == ':' || *c == '-' || *c == '[' || *c == ']' || (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z'))) set.address[n++] = *c, set.address[n] = 0; }
        if (e->type == SDL_KEYDOWN) switch (e->key.keysym.scancode) {
        case SDL_SCANCODE_BACKSPACE: if (n) set.address[n - 1] = 0; break;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: typing = 0; SDL_StopTextInput(); if (n) join(set.address); break;
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_F12: typing = 0; SDL_StopTextInput(); break;
        default: break;
        }
        return DO_NOTHING;
    }
    if (e->type == SDL_KEYDOWN) {
        SDL_Scancode s = e->key.keysym.scancode;
#ifdef HANDHELD
        if (!capture) {
            if (s == SDL_SCANCODE_LCTRL) s = SDL_SCANCODE_RETURN; else if (s == SDL_SCANCODE_LALT) s = SDL_SCANCODE_ESCAPE;
            else if (s == SDL_SCANCODE_SPACE || s == SDL_SCANCODE_HOME) s = SDL_SCANCODE_F12;
        }
#endif
        if (capture) {
            if (e->key.repeat) return DO_NOTHING;
            if (s == SDL_SCANCODE_F12 || (s == SDL_SCANCODE_ESCAPE && (page == PAGE_PAD || page == PAGE_KEYS2 || sel != A_MENU))) { capture = 0; return DO_NOTHING; }
            if (page == PAGE_PAD) return DO_NOTHING;
            if (s == SDL_SCANCODE_F11) { snprintf(note, sizeof note, "F11 und F12 sind fest vergeben."); capture = 0; return DO_NOTHING; }
            if (page == PAGE_KEYS2) {
                for (int a = 0; a < A_STICK; a++) if (set.key2[a].id == (int)s) set.key2[a] = (Bind){0};
                set.key2[sel] = (Bind){B_KEY, s};
            } else bind_set(set.key, sel, slot, (Bind){B_KEY, s});
            capture = 0;
            return DO_NOTHING;
        }
        switch (s) {
        case SDL_SCANCODE_UP: return nav(1);
        case SDL_SCANCODE_DOWN: return nav(2);
        case SDL_SCANCODE_LEFT: return nav(4);
        case SDL_SCANCODE_RIGHT: return nav(8);
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_X: return e->key.repeat ? DO_NOTHING : nav(16);
        case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: return e->key.repeat ? DO_NOTHING : nav(32);
        case SDL_SCANCODE_DELETE: if (page != PAGE_MAIN && page < PAGE_WHO && sel < actions() && bind_at(sel, slot)) *bind_at(sel, slot) = (Bind){0}; return DO_NOTHING;
        case SDL_SCANCODE_F12: if (starting) return nav(32); settings_save(); return DO_CLOSE;
        default: return DO_NOTHING;
        }
    }
    if (capture) return DO_NOTHING;
    if (e->type == SDL_MOUSEMOTION || (e->type == SDL_MOUSEBUTTONDOWN && e->button.button == SDL_BUTTON_LEFT)) {
        /* nur echte Bewegung zaehlt, nicht ein Fenster, das unter dem Zeiger waechst */
        int ox = gx, oy = gy;
        SDL_GetGlobalMouseState(&gx, &gy);
        if (e->type == SDL_MOUSEMOTION && gx == ox && gy == oy) return DO_NOTHING;
        int x = e->type == SDL_MOUSEMOTION ? e->motion.x : e->button.x, y = e->type == SDL_MOUSEMOTION ? e->motion.y : e->button.y, i = hit(x, y);
        if (i < 0) return DO_NOTHING;
        sel = i;
        if (page == PAGE_KEYS || page == PAGE_PAD) slot = x >= slot_x[1];
        if (e->type == SDL_MOUSEBUTTONDOWN) return nav(16);
    }
    return DO_NOTHING;
}
/* einmal je Bild: Controller im Menue und beim Belegen */
int menu_tick(void) {
    Pad *p = pad_current();
    if (page == PAGE_NET) { n_games = net_search(games, GAMES); if (hidden(sel)) sel = N_BACK; }
    if (page == PAGE_LINK && !typing) { n_cables = link_state ? 0 : link_search(cables, GAMES); if (hidden(sel)) sel = link_state ? K_LEAVE : K_HOST; }
    if (page == PAGE_LOBBY && net_state == NET_OFF) { open_page(PAGE_NET); }
    if (page == PAGE_LOBBY && hidden(sel)) sel = L_LEAVE;
    if (page == PAGE_PAD && !p) { open_page(PAGE_MAIN); snprintf(note, sizeof note, "Controller wurde getrennt."); }
    if (capture) {
        Bind b;
        if (SDL_GetTicks() > capture_end) capture = 0;
        if (page == PAGE_PAD && p) {
            int hitb = pad_capture(p, &b);
            if (wait_release) { if (!hitb) wait_release = 0; }
            else if (hitb) { bind_set(p->map->b, sel, slot, b); capture = 0; }
        }
        nav_old = ~0;
        return DO_NOTHING;
    }
    int v = pad_nav(), fresh = v & ~nav_old;
    u32 t = SDL_GetTicks();
    if (nav_old == ~0) { if (v) return DO_NOTHING; nav_old = 0; return DO_NOTHING; }   /* erst loslassen */
    if (fresh & 15) nav_next = t + 400;
    else if (v & 15 && t > nav_next) fresh |= v & 15, nav_next = t + 120;
    nav_old = v;
    if (fresh & 64) { if (starting) return nav(32); settings_save(); return DO_CLOSE; }
    return fresh ? nav(fresh) : DO_NOTHING;
}
static void clip(char *s, int cols) {        /* auf Spalten kuerzen, ohne Umlaute zu zerschneiden */
    const char *p = s;
    for (int n = 0; *p; n++) { const char *q = p; glyph(&p); if (n == cols - 1 && *p) { strcpy((char *)q, "."); return; } }
}
void menu_draw(SDL_Renderer *r) {
    int w, h, n = rows();
    char v[160], title[80];
    rom_title(title, sizeof title);
    clip(title, 38);
    SDL_GetRendererOutputSize(r, &w, &h);
    for (int i = 0; i < rows(); i++) n -= hidden(i);
    float k = h / (n + 5.5f) / (FONT_H * 1.12f);
    if (k > w / (64.0f * FONT_W)) k = w / (64.0f * FONT_W);
    if (k > h / 24.0f / FONT_H) k = h / 24.0f / FONT_H;
    float cw = FONT_W * k;
    int small = !wide_page();
    row_h = FONT_H * 1.12f * k; box_w = (small ? 46 : 60) * cw; box_x = small ? w * 0.05f : (w - box_w) / 2;
    float bh = (n + 4.4f) * row_h, y = (h - bh) / 2, x = box_x + 2 * cw;
    if (small) y = h - bh - h * 0.08f;       /* unten links, damit man das Spiel dahinter sieht */
    else if (!starting) fill(r, 0, 0, w, h, 0x90000000);
    fill(r, box_x, y, box_w, bh, small ? 0xD0141A28 : 0xF0141A28);
    fill(r, box_x, y, box_w, row_h * 0.12f, 0xFFE0A030);
    y += row_h * 0.6f;
    ui_text(r, x, y, k, 0xE0A030, page == PAGE_REC ? "Aufzeichnungen" : page == PAGE_LINK ? "Linkkabel" : page == PAGE_MODS ? "Mods" : page == PAGE_SAVES ? "Spielstände mitnehmen" : page == PAGE_START ? (*title ? title : "Startmenü") : page == PAGE_NET ? "Mehrspieler im Netzwerk" : page == PAGE_LOBBY ? (net_state == NET_HOSTING ? "Eigenes Netzwerkspiel" : "Warte auf den Gastgeber") : page == PAGE_MAIN ? "Einstellungen" : page == PAGE_KEYS ? "Tastatur belegen" : page == PAGE_KEYS2 ? "Zweite Tastaturbelegung" : page == PAGE_WHO ? "Geräte ein und aus" : "Controller belegen");
    if (page == PAGE_PAD && pad_current()) { snprintf(v, sizeof v, "%s", pad_current()->name); clip(v, 34); ui_text(r, box_x + box_w - (ui_columns(v) + 2) * cw, y, k, 0x8090A8, v); }
    y += row_h * 1.4f;
    slot_x[0] = box_x + 23 * cw; slot_x[1] = box_x + 41 * cw;
    n = rows();
    for (int i = 0; i < n; i++, y += row_h) {
        row_y[i] = y;
        if (hidden(i)) { y -= row_h; continue; }
        if (small) {
            static const char *start_label[S_N] = {"Weitermachen", "Spielen", "Stand laden", "Export und Import", "Aufzeichnungen", "Mods", "Mehrspieler im Netzwerk", "Einstellungen", "Beenden"};
            static const char *net_label[N_N] = {"Spiel eröffnen", "Beitreten", "Gefunden", "Gefunden", "Gefunden", "Gefunden", "Zurück"};
            static const char *lobby_label[L_N] = {"Adresse", "Spieler", "Beginnt mit", "Steuern", "Los geht's", "Abbrechen"};
            if (i == sel) fill(r, box_x + cw, y, box_w - 2 * cw, row_h, 0xFF2C4A78);
            static const char *link_label[K_N] = {"Anbieten", "Einstecken", "Gefunden", "Gefunden", "Gefunden", "Gefunden", "Ziehen", "Zurück"};
            static const char *saves_label[V_N] = {"Exportieren", "Importieren", "Zurück"};
            char mod_label[60];
            const char *rec_label = page != PAGE_REC ? "" : i == R_MODE ? "Enter:" : i >= R_BACK ? "Zurück" : recs[i - R_FILE].when;
            snprintf(mod_label, sizeof mod_label, "%s", page == PAGE_MODS && i < n_mods ? mods[i].name : "Zurück");
            clip(mod_label, 28);
            ui_text(r, x, y, k, header(i) ? 0x6FA8DC : i == sel ? 0xFFFFFF : 0xC8D0DC, page == PAGE_LINK ? link_label[i] : page == PAGE_REC ? rec_label : page == PAGE_MODS ? mod_label : page == PAGE_SAVES ? saves_label[i] : page == PAGE_START ? start_label[i] : page == PAGE_NET ? net_label[i] : lobby_label[i]);
            value(i, v, sizeof v);
            float vx = page == PAGE_MODS ? 32 : page == PAGE_REC ? 24 : 15.5f;
            clip(v, page == PAGE_MODS ? 12 : page == PAGE_SAVES ? 27 : 30);
            int arrows = ((page == PAGE_LINK && i == K_HOST) || (page == PAGE_START && i == S_LOAD) || (page == PAGE_LOBBY && (i == L_FROM || i == L_TURNS)) || (page == PAGE_SAVES && i == V_IMPORT && n_found > 1)) && i == sel;
            if (arrows) ui_text(r, box_x + 14 * cw, y, k, 0xE0A030, "‹");
            ui_text(r, box_x + vx * cw, y, k, 0xC8D0DC, v);
            if (arrows) ui_text(r, box_x + (16.5f + ui_columns(v)) * cw, y, k, 0xE0A030, "›");
            continue;
        }
        if (header(i)) { ui_text(r, x, y, k, 0x6FA8DC, label[i]); continue; }
        int on = i == sel;
        if (on) fill(r, box_x + cw, y, box_w - 2 * cw, row_h, 0xFF2C4A78);
        u32 c = on ? 0xFFFFFF : 0xC8D0DC;
        if (page == PAGE_MAIN) {
            ui_text(r, x + (i == M_RESUME ? 0 : 2 * cw), y, k, c, i == M_RESUME && starting ? "Zurück zum Startmenü" : i == M_TITLE && playing() ? "Netzwerkspiel verlassen" : label[i]);
            value(i, v, sizeof v - 8);
            clip(v, 26);
            int arrows = on && *v && i != M_PAD && i != M_WHO && i != M_LINK;
            if (arrows) ui_text(r, box_x + 28 * cw, y, k, 0xE0A030, "‹");
            ui_text(r, box_x + 30 * cw, y, k, c, v);
            if (arrows) ui_text(r, box_x + (31 + ui_columns(v)) * cw, y, k, 0xE0A030, "›");
        } else if (i >= actions()) ui_text(r, x, y, k, c, i == actions() ? "Auf Standard zurücksetzen" : "Zurück");
        else if (page == PAGE_WHO) {
            char what[40];
            if (i < 2) snprintf(v, sizeof v, "%s", i ? "Zweite Tastaturbelegung" : "Tastatur");
            else snprintf(v, sizeof v, "%d: %s", i - 1, i - 2 < n_pads ? pads[i - 2].name : "nicht angeschlossen");
            clip(v, 27);
            ui_text(r, x, y, k, i - 2 >= n_pads ? 0x707888 : c, v);
            snprintf(what, sizeof what, "%s", set.off[i] ? "aus" : device_on(i) || i - 2 >= n_pads ? "steuert mit" : "steuert mit (gerade aus)");
            if (on) ui_text(r, box_x + 30 * cw, y, k, 0xE0A030, "‹");
            ui_text(r, box_x + 32 * cw, y, k, c, what);
            if (on) ui_text(r, box_x + (33 + ui_columns(what)) * cw, y, k, 0xE0A030, "›");
        } else {
            ui_text(r, x, y, k, c, action_name[i]);
            for (int s = 0; s < 2 && bind_at(i, s); s++) {
                int act = on && s == slot;
                if (act) fill(r, slot_x[s] - cw * 0.5f, y, 17 * cw, row_h, capture ? 0xFFB05020 : 0xFF4A78B8);
                bind_name(bind_at(i, s), page == PAGE_PAD ? pad_current() : 0, v, sizeof v);
                clip(v, 16);
                ui_text(r, slot_x[s], y, k, c, act && capture ? (page != PAGE_PAD ? "Taste drücken" : "Knopf drücken") : v);
            }
        }
    }
    const char *help = typing ? "Adresse des Gastgebers tippen · Enter: verbinden · Esc" : page == PAGE_REC ? ((const char *[]){"Enter: abspielen · oben umschalten", "Enter macht einen Film · oben umschalten", "Enter exportiert · oben umschalten", "Enter löscht · oben umschalten"})[rec_do] : page == PAGE_LINK ? (link_state == LINK_ON ? "Jetzt im Spiel den Mehrspielermodus wählen." : link_state ? "Das Spiel läuft so lange weiter." : "Das andere Spiel braucht ebenfalls " MENU_KEY ", Linkkabel") : page == PAGE_MODS ? (n_mods ? "Enter: an/aus · weitere ins Fenster ziehen" : "Mod (Ordner oder ZIP) ins Fenster ziehen") : page == PAGE_SAVES ? "ZIP geht auch direkt ins Fenster" : page == PAGE_START ? "Pfeile: wählen · Enter: los" : page == PAGE_NET ? (n_games ? "Pfeile: wählen · Enter · Esc: zurück" : "Suche Spiele im eigenen Netz ...")
        : page == PAGE_LOBBY ? (net_state == NET_HOSTING ? "Mitspieler starten dasselbe Spiel und treten bei." : "Der Gastgeber startet das Spiel.") : capture ? (page != PAGE_PAD ? "Gewünschte Taste drücken · F12 bricht ab" : "Knopf drücken oder Stick bewegen · Esc bricht ab")
        : page == PAGE_WHO ? "Links/rechts: an oder aus · Esc: zurück" : page == PAGE_MAIN ? "Pfeile: wählen und ändern · Enter · " MENU_KEY ": zurück ins Spiel" : "Enter: neu belegen · Entf: leeren · Esc: zurück";
    const char *line = *note ? note : help;
    float fit = (small ? 42.0f : 56.0f) / ui_columns(line);
    ui_text(r, x, y + row_h * 0.6f, fit < 1 ? k * fit : k, *note ? 0xFFC060 : 0x8090A8, line);
}

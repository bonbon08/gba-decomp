/* Fenster, Ton, Tastatur, Controller und Einstellungsmenue ueber SDL 2 */
#include <SDL.h>
#include <stdlib.h>
#include "font.h"
#include "recomp.h"
#include "video.h"
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex, *font;
static SDL_AudioDeviceID audio;
static SDL_GameController *pads[4];
static int menu, row, page, grab = -1, slot = 1, full, tex_w, tex_h, volume = 8, whole, quit, turbo;
static char note[100], game[40];
static u32 note_until;
static const char *const key_names[10] = {"A", "B", "Select", "Start", "Rechts", "Links", "Hoch", "Runter", "R", "L"};
static const int key_default[10] = {SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_RETURN, SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_S, SDL_SCANCODE_A};
static int keys[10];

static void tell(const char *text) { snprintf(note, sizeof note, "%s", text); note_until = SDL_GetTicks() + 2500; }

/* --- Einstellungen --- */
static struct { const char *name; int *value, low, high; } options[] = {
    {"aufloesung", &hd, 1, MAX_HD}, {"glaetten", &smooth, 0, 1}, {"lcd", &lcd, 0, 1}, {"raster", &raster, 0, 1}, {"vollbild", &full, 0, 1},
    {"ganze_vielfache", &whole, 0, 1}, {"lautstaerke", &volume, 0, 10}, {"platz", &slot, 1, 9}};
#define N_OPTIONS (int)(sizeof options / sizeof *options)
static void settings_path(char *to, size_t n) { snprintf(to, n, "%s/einstellungen.txt", data_dir() ? data_dir() : "."); }
void settings_load(void) {
    char p[1200], name[40];
    int v;
    memcpy(keys, key_default, sizeof keys);
    settings_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fscanf(f, "%39s %d", name, &v) == 2) {
        for (int i = 0; i < N_OPTIONS; i++) if (!strcmp(name, options[i].name) && v >= options[i].low && v <= options[i].high) *options[i].value = v;
        for (int i = 0; i < 10; i++) if (!strcmp(name, key_names[i]) && v > 0 && v < SDL_NUM_SCANCODES) keys[i] = v;
    }
    fclose(f);
}
static void settings_save(void) {
    char p[1200];
    settings_path(p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) return;
    for (int i = 0; i < N_OPTIONS; i++) fprintf(f, "%s %d\n", options[i].name, *options[i].value);
    for (int i = 0; i < 10; i++) fprintf(f, "%s %d\n", key_names[i], keys[i]);
    fclose(f);
}

/* --- Eingabe --- */
static u16 input(void) {
    const u8 *k = SDL_GetKeyboardState(0);
    u16 v = 0;
    for (int i = 0; i < 10; i++) if (k[keys[i]]) v |= 1 << i;
    for (int i = 0; i < 4; i++) if (pads[i]) {
        static const u8 b[10] = {SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
            SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_LEFTSHOULDER};
        for (int j = 0; j < 10; j++) if (SDL_GameControllerGetButton(pads[i], b[j])) v |= 1 << j;
        int x = SDL_GameControllerGetAxis(pads[i], SDL_CONTROLLER_AXIS_LEFTX), y = SDL_GameControllerGetAxis(pads[i], SDL_CONTROLLER_AXIS_LEFTY);
        v |= (x > 14000) << 4 | (x < -14000) << 5 | (y < -14000) << 6 | (y > 14000) << 7;
    }
    if ((v & 0x30) == 0x30) v &= ~0x30;         /* Gegenrichtungen zugleich gab es am Geraet nicht */
    if ((v & 0xC0) == 0xC0) v &= ~0xC0;
    return v;
}
static void open_pads(void) {
    for (int i = 0; i < 4; i++) if (pads[i] && !SDL_GameControllerGetAttached(pads[i])) { SDL_GameControllerClose(pads[i]); pads[i] = 0; }
    for (int j = 0; j < SDL_NumJoysticks(); j++) if (SDL_IsGameController(j)) {
        int have = 0, spot = -1;
        for (int i = 0; i < 4; i++) {
            if (!pads[i]) { if (spot < 0) spot = i; }
            else if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[i])) == SDL_JoystickGetDeviceInstanceID(j)) have = 1;
        }
        if (!have && spot >= 0) pads[spot] = SDL_GameControllerOpen(j);
    }
}

/* --- Schrift --- */
static void font_init(void) {
    static u32 px[FONT_N * FONT_H][FONT_W];
    u32 *to = &px[0][0];
    for (int i = 0; i < FONT_N * FONT_H * FONT_W; i++) to[i] = (u32)((font_bits[i / 2] >> (i & 1 ? 0 : 4) & 15) * 17) << 24 | 0xFFFFFF;
    font = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, FONT_W, FONT_N * FONT_H);
    SDL_UpdateTexture(font, 0, px, FONT_W * 4);
    SDL_SetTextureBlendMode(font, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(font, SDL_ScaleModeLinear);
}
static int glyph(const char **s) {
    const u8 *p = (const u8 *)*s;
    int c = *p++;
    if (c >= 0xC0 && *p) c = (c & 31) << 6 | (*p++ & 63);
    *s = (const char *)p;
    for (int i = 0; i < FONT_N; i++) if (font_chars[i] == c) return i;
    return '?' - 32;
}
static float text(float x, float y, float k, u32 color, const char *s) {
    SDL_SetTextureColorMod(font, color >> 16, color >> 8, color);
    for (; *s; x += FONT_W * k) {
        SDL_Rect a = {0, glyph(&s) * FONT_H, FONT_W, FONT_H};
        SDL_FRect b = {x, y, FONT_W * k, FONT_H * k};
        SDL_RenderCopyF(ren, font, &a, &b);
    }
    return x;
}

/* --- Menue --- */
static void state_path(char *to, size_t n) { snprintf(to, n, "%s/%016llx.%d.state", data_dir() ? data_dir() : ".", (unsigned long long)rom_id(), slot); }
static void save_state(void) { char p[1200]; state_path(p, sizeof p); tell(state_save(p) ? "Gespeichert" : "Speichern fehlgeschlagen"); }
static void load_state(void) { char p[1200]; state_path(p, sizeof p); tell(state_load(p) ? "Geladen" : "Kein passender Speicherstand"); }
static void set_full(int on) { full = on; SDL_SetWindowFullscreen(win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }
enum { GO, SLOT, SAVE, LOAD, SCALE, SMOOTH, LCD, RASTER, WHOLE, FULL, VOLUME, KEYS, RESET, QUIT, ROWS };
static void menu_line(int i, char *t, char *v, size_t n) {
    static const char *const name[ROWS] = {"Weiter", "Speicherplatz", "Stand speichern", "Stand laden", "Auflösung", "Kanten glätten", "Blasse LCD-Farben",
        "Bildpunktraster", "Nur ganze Vielfache", "Vollbild", "Lautstärke", "Tasten belegen", "Neustart", "Beenden"};
    *v = 0;
    if (page) {
        snprintf(t, n, "%s", i < 10 ? key_names[i] : i == 10 ? "Vorgabe wiederherstellen" : "Zurück");
        if (i < 10) snprintf(v, n, "%s", grab == i ? "Taste drücken" : SDL_GetScancodeName(keys[i]));
        return;
    }
    snprintf(t, n, "%s", name[i]);
    const char *yes[2] = {"aus", "an"};
    switch (i) {
    case SLOT: snprintf(v, n, "%d", slot); break;
    case SCALE: snprintf(v, n, "%dx", hd); break;
    case SMOOTH: snprintf(v, n, "%s", yes[smooth]); break;
    case LCD: snprintf(v, n, "%s", yes[lcd]); break;
    case RASTER: snprintf(v, n, "%s", yes[raster]); break;
    case WHOLE: snprintf(v, n, "%s", yes[whole]); break;
    case FULL: snprintf(v, n, "%s", yes[full]); break;
    case VOLUME: snprintf(v, n, "%d", volume); break;
    }
}
static int rows(void) { return page ? 12 : ROWS; }
static void menu_use(int dir) {
    if (page) {
        if (dir) return;
        if (row < 10) grab = row;
        else if (row == 10) memcpy(keys, key_default, sizeof keys);
        else { page = 0; row = KEYS; }
        return;
    }
    int step = dir ? dir : 1;
    switch (row) {
    case GO: if (!dir) menu = 0; break;
    case SLOT: slot = (slot - 1 + step + 9) % 9 + 1; break;
    case SAVE: if (!dir) { save_state(); menu = 0; } break;
    case LOAD: if (!dir) { load_state(); menu = 0; } break;
    case SCALE: hd = (hd - 1 + step + MAX_HD) % MAX_HD + 1; break;
    case SMOOTH: smooth ^= 1; if (smooth && hd < 2) hd = 4; break;
    case LCD: lcd ^= 1; break;
    case RASTER: raster ^= 1; if (raster && hd < 3) hd = 4; break;
    case WHOLE: whole ^= 1; break;
    case FULL: set_full(!full); break;
    case VOLUME: volume += step; volume = volume < 0 ? 0 : volume > 10 ? 10 : volume; break;
    case KEYS: if (!dir) { page = 1; row = 0; } break;
    case RESET: if (!dir) { save_flush(); machine_reset(); menu = 0; } break;
    case QUIT: if (!dir) quit = 1; break;
    }
}
static void menu_close(void) { menu = page = 0; grab = -1; settings_save(); }
static void show(void) {
    u32 *px; int w, h, ow, oh;
    video_image(&px, &w, &h);
    if (w != tex_w || h != tex_h) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        tex_w = w; tex_h = h;
    }
    SDL_UpdateTexture(tex, 0, px, w * 4);
    SDL_GetRendererOutputSize(ren, &ow, &oh);
    SDL_Rect r = {0, 0, ow, oh};
    int even = 0;
    if (whole && ow >= SCREEN_W && oh >= SCREEN_H) {
        int k = ow / SCREEN_W < oh / SCREEN_H ? ow / SCREEN_W : oh / SCREEN_H;
        r.w = k * SCREEN_W; r.h = k * SCREEN_H;
        even = r.w % w == 0;
    } else if (ow * 2 > oh * 3) r.w = oh * 3 / 2; else r.h = ow * 2 / 3;
    r.x = (ow - r.w) / 2; r.y = (oh - r.h) / 2;
    SDL_SetTextureScaleMode(tex, even || (hd == 1 && !smooth) ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, 0, &r);
    float k = oh / 20.0f / FONT_H, line = FONT_H * k * 1.1f, cw = FONT_W * k;
    if (menu) {
        if (cw * 48 > ow) { k *= ow / (cw * 48); line = FONT_H * k * 1.1f; cw = FONT_W * k; }
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 10, 14, 24, 215);
        SDL_RenderFillRect(ren, 0);
        float x = (ow - cw * 44) / 2, y = (oh - line * 17) / 2;
        text(x, y, k, 0xE0A030, page ? "Tasten belegen" : game);
        for (int i = 0; i < rows(); i++) {
            char t[80], v[80];
            menu_line(i, t, v, sizeof t);
            u32 c = i == row ? 0xFFFFFF : 0xA8B4C8;
            float at = y + line * (i + 1.6f);
            if (i == row) { SDL_SetRenderDrawColor(ren, 60, 90, 140, 160); SDL_FRect f = {x - cw * 0.5f, at, cw * 45, line}; SDL_RenderFillRectF(ren, &f); }
            text(x, at, k, c, t);
            text(x + cw * 27, at, k, c, v);
        }
    } else if (SDL_GetTicks() < note_until) {
        float x = r.x + cw, y = r.y + r.h - line * 1.4f;
        text(x + 2, y + 2, k, 0, note);
        text(x, y, k, 0xFFFFFF, note);
    }
    SDL_RenderPresent(ren);
}
static void events_poll(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        int move = 0, use = -2;
        if (e.type == SDL_QUIT) quit = 1;
        else if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_CONTROLLERDEVICEREMOVED) open_pads();
        else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
            int b = e.cbutton.button;
            if (b == SDL_CONTROLLER_BUTTON_GUIDE || b == SDL_CONTROLLER_BUTTON_Y) { if (menu) menu_close(); else { menu = 1; row = 0; } }
            else if (menu) {
                if (b == SDL_CONTROLLER_BUTTON_DPAD_UP) move = -1;
                if (b == SDL_CONTROLLER_BUTTON_DPAD_DOWN) move = 1;
                if (b == SDL_CONTROLLER_BUTTON_DPAD_LEFT) use = -1;
                if (b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) use = 1;
                if (b == SDL_CONTROLLER_BUTTON_A) use = 0;
                if (b == SDL_CONTROLLER_BUTTON_B) menu_close();
            }
        } else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
            int on = e.type == SDL_KEYDOWN;
            SDL_Scancode s = e.key.keysym.scancode;
            if (s == SDL_SCANCODE_TAB) { turbo = on; continue; }
            if (!on) continue;
            if (menu && grab >= 0) { if (!e.key.repeat && s != SDL_SCANCODE_F12) { if (s != SDL_SCANCODE_ESCAPE) keys[grab] = s; grab = -1; } continue; }
            if (s == SDL_SCANCODE_F12 || (s == SDL_SCANCODE_ESCAPE && !menu)) { if (e.key.repeat) continue; if (menu) menu_close(); else { menu = 1; row = 0; } continue; }
            if (menu) {
                if (s == SDL_SCANCODE_UP) move = -1;
                if (s == SDL_SCANCODE_DOWN) move = 1;
                if (s == SDL_SCANCODE_LEFT) use = -1;
                if (s == SDL_SCANCODE_RIGHT) use = 1;
                if (s == SDL_SCANCODE_RETURN && !e.key.repeat) use = 0;
                if (s == SDL_SCANCODE_ESCAPE) { if (page) { page = 0; row = KEYS; } else menu_close(); }
            } else if (!e.key.repeat) {
                if (s == SDL_SCANCODE_F5) save_state();
                if (s == SDL_SCANCODE_F7) load_state();
                if (s == SDL_SCANCODE_F11) { set_full(!full); settings_save(); }
            }
        }
        if (move) row = (row + move + rows()) % rows();
        if (use > -2) { menu_use(use); if (!menu) menu_close(); }
    }
}
int window_main(const char *title) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    snprintf(game, sizeof game, "%s", title);
    win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 640, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    ren = win ? SDL_CreateRenderer(win, -1, 0) : 0;
    if (!ren) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_AudioSpec want = {.freq = RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 512};
    audio = SDL_OpenAudioDevice(0, 0, &want, 0, 0);
    if (audio) SDL_PauseAudioDevice(audio, 0);
    font_init();
    open_pads();
    if (full) set_full(1);
    tell("F12 oder Esc: Einstellungen");
    u64 freq = SDL_GetPerformanceFrequency(), due = SDL_GetPerformanceCounter(), drawn = 0;
    while (!quit) {
        events_poll();
        if (menu) { show(); SDL_Delay(16); due = SDL_GetPerformanceCounter(); continue; }
        m.keys = input();
        script_step(m.frame);
        script_note(m.frame);
        keys_update();
        run_frame();
        if (m.frame % 60 == 0) save_flush();
        if (m.crashed && note_until < SDL_GetTicks()) tell("Das Spiel ist abgestürzt");
        static i16 buf[4096 * 2];
        int n = audio_take(buf, 4096);
        u64 now = SDL_GetPerformanceCounter();
        if (turbo) { due = now; if (now - drawn > freq / 30) { show(); drawn = now; } continue; }
        for (int i = 0; i < n * 2; i++) buf[i] = buf[i] * volume / 10;
        if (audio && SDL_GetQueuedAudioSize(audio) < RATE * 4 / 8) SDL_QueueAudio(audio, buf, n * 4);
        due += freq * FRAME_CYCLES / CLOCK;
        if (now > due + freq / 5) due = now;                    /* zu weit zurueck: nicht nachholen */
        while ((now = SDL_GetPerformanceCounter()) < due) SDL_Delay((due - now) * 1000 / freq > 1 ? (due - now) * 1000 / freq - 1 : 0);
        show();
    }
    settings_save();
    SDL_Quit();
    return 0;
}

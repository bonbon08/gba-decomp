/* Die Originalfirmware des RG350M bringt SDL 2.0.2 mit. Was dort fehlt, wird hier ersetzt; neuere Fassungen nehmen ihre eigenen Funktionen */
#ifdef HANDHELD
#define _GNU_SOURCE
#include <dlfcn.h>
#define NO_OLDSDL
#include "ui.h"
#include <string.h>
/* erst zur Laufzeit nachsehen: ein direkter Verweis braeche schon das Laden oder den ersten Aufruf ab */
#define HAVE(name) ({ static __typeof__(&name) f; static int asked; if (!asked) asked = 1, f = (__typeof__(&name))dlsym(RTLD_DEFAULT, #name); f; })

static u8 ring[1 << 17];                     /* 0,7 Sekunden */
static unsigned put, got;                    /* laufen frei, Differenz: Fuellstand */
static void SDLCALL play(void *arg, u8 *out, int n) {
    (void)arg;
    int have = put - got;
    if (have > n) have = n;
    for (int i = 0; i < have; i++) out[i] = ring[got++ % sizeof ring];
    memset(out + have, 0, n - have);
}
SDL_AudioCallback old_callback(void) { return HAVE(SDL_QueueAudio) ? 0 : play; }
int old_QueueAudio(SDL_AudioDeviceID dev, const void *data, u32 n) {
    if (HAVE(SDL_QueueAudio)) return HAVE(SDL_QueueAudio)(dev, data, n);
    SDL_LockAudioDevice(dev);
    if (n > sizeof ring - (put - got)) n = (sizeof ring - (put - got)) & ~3u;
    for (u32 i = 0; i < n; i++) ring[put++ % sizeof ring] = ((const u8 *)data)[i];
    SDL_UnlockAudioDevice(dev);
    return 0;
}
u32 old_GetQueuedAudioSize(SDL_AudioDeviceID dev) {
    if (HAVE(SDL_GetQueuedAudioSize)) return HAVE(SDL_GetQueuedAudioSize)(dev);
    SDL_LockAudioDevice(dev);
    u32 n = put - got;
    SDL_UnlockAudioDevice(dev);
    return n;
}
void old_ClearQueuedAudio(SDL_AudioDeviceID dev) {
    if (HAVE(SDL_ClearQueuedAudio)) { HAVE(SDL_ClearQueuedAudio)(dev); return; }
    SDL_LockAudioDevice(dev);
    got = put;
    SDL_UnlockAudioDevice(dev);
}
u32 old_GetGlobalMouseState(int *x, int *y) { return HAVE(SDL_GetGlobalMouseState) ? HAVE(SDL_GetGlobalMouseState)(x, y) : SDL_GetMouseState(x, y); }
SDL_JoystickID old_JoystickGetDeviceInstanceID(int i) { return HAVE(SDL_JoystickGetDeviceInstanceID) ? HAVE(SDL_JoystickGetDeviceInstanceID)(i) : -1; }
static SDL_Rect whole(const SDL_FRect *f) {  /* Kanten runden, nicht die Breite, damit Nachbarn aneinanderstossen */
    int x = f->x + .5f, y = f->y + .5f;
    return (SDL_Rect){x, y, (int)(f->x + f->w + .5f) - x, (int)(f->y + f->h + .5f) - y};
}
int old_RenderCopyF(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *from, const SDL_FRect *to) {
    if (HAVE(SDL_RenderCopyF)) return HAVE(SDL_RenderCopyF)(r, t, from, to);
    return SDL_RenderCopy(r, t, from, to ? &(SDL_Rect){whole(to).x, whole(to).y, whole(to).w, whole(to).h} : 0);
}
extern int SDLCALL SDL_RenderSetVSync(SDL_Renderer *r, int on);        /* ab 2.0.18, fehlt in aelteren Koepfen */
int old_RenderSetVSync(SDL_Renderer *r, int on) { return HAVE(SDL_RenderSetVSync) ? HAVE(SDL_RenderSetVSync)(r, on) : -1; }
int old_RenderFillRectF(SDL_Renderer *r, const SDL_FRect *f) {
    if (HAVE(SDL_RenderFillRectF)) return HAVE(SDL_RenderFillRectF)(r, f);
    SDL_Rect a = whole(f);
    return SDL_RenderFillRect(r, &a);
}
#else
typedef int empty_unit;
#endif

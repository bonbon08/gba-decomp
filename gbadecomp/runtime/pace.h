/* Ton ausgeben und Takt halten; in allen drei Projekten gleich, nur window.c bindet das ein.
   Vorher festlegen: PACE_RATE (Werte je Sekunde), PACE_CH (Kanaele) */
#ifdef HANDHELD
enum { TAPS = 8, PACE_BLOCK = 1536 };                  /* bei 512 reisst der Ton ab, wenn der eine Kern voll zu tun hat */
#elif defined(__SWITCH__)
enum { TAPS = 16, PACE_BLOCK = 1024 };                 /* siehe unten; 512 sind dort kuerzer als drei Takte des Tonsystems */
#else
enum { TAPS = 16, PACE_BLOCK = 512 };
#endif
/* Ausgegeben wird immer mit 48000, das nimmt jede Tonkarte ohne Umrechnen; das System des RG350M wuerde sonst grob umrechnen, und das kratzt.
   So viel soll vorraetig sein: was das Geraet auf einmal abholt und zwei Bilder */
enum { PACE_OUT = 48000, PACE_FILL = PACE_BLOCK + PACE_OUT / 30, PHASES = 256 };
static SDL_AudioDeviceID dev;
#ifdef __SWITCH__
/* SDL wartet dort, bis es einen Puffer im Zustand "spielt" antrifft. Verschlaeft der Tonfaden das, wartet er fuer immer und alles bleibt stumm.
   Er hat aber den niedrigsten Vorrang und kommt nur dran, wenn das Spiel schlaeft. Aendern kann ihn nur er selbst, darum holt er den Ton hier ab */
static u8 ring[1 << 17];
static unsigned ring_put, ring_got;           /* laufen frei, Differenz: Fuellstand */
static int ring_first;
static void SDLCALL ring_play(void *arg, u8 *out, int n) {
    (void)arg;
    if (ring_first) { ring_first = 0; if (SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH)) fprintf(stderr, "Ton: Vorrang: %s\n", SDL_GetError()); }
    int have = ring_put - ring_got;
    if (have > n) have = n;
    for (int i = 0; i < have; i++) out[i] = ring[ring_got++ % sizeof ring];
    memset(out + have, 0, n - have);
}
static int ring_queue(SDL_AudioDeviceID d, const void *data, u32 n) {
    SDL_LockAudioDevice(d);
    if (n > sizeof ring - (ring_put - ring_got)) n = (sizeof ring - (ring_put - ring_got)) & ~3u;
    for (u32 i = 0; i < n; i++) ring[ring_put++ % sizeof ring] = ((const u8 *)data)[i];
    SDL_UnlockAudioDevice(d);
    return 0;
}
static u32 ring_size(SDL_AudioDeviceID d) { SDL_LockAudioDevice(d); u32 n = ring_put - ring_got; SDL_UnlockAudioDevice(d); return n; }
static void ring_clear(SDL_AudioDeviceID d) { SDL_LockAudioDevice(d); ring_got = ring_put; SDL_UnlockAudioDevice(d); }
#define SDL_QueueAudio ring_queue
#define SDL_GetQueuedAudioSize ring_size
#define SDL_ClearQueuedAudio ring_clear
#endif
static struct { double pos, level; float step[PACE_CH]; i16 last[PACE_CH]; int dry; } tone = {.dry = 1};

static float taps[PHASES][TAPS];
static void taps_make(void) {                /* Tiefpass zum Umrechnen: sin(x)/x unter einem Kaiserfenster */
    for (int p = 0; p < PHASES; p++) {
        double sum = 0;
        for (int i = 0; i < TAPS; i++) {
            double x = i - (TAPS / 2 - 1) - (double)p / PHASES, w = 1 - x * x / (TAPS / 2.0 * TAPS / 2.0), b = 1, t = 1;
            for (int k = 1; w > 0 && k < 20; k++) b += t *= 36 * w / (4.0 * k * k);       /* Besselfunktion, beta 6 */
            taps[p][i] = w > 0 ? b * (fabs(x) < 1e-9 ? 0.92 : sin(M_PI * 0.92 * x) / (M_PI * x)) : 0;
            sum += taps[p][i];
        }
        for (int i = 0; i < TAPS; i++) taps[p][i] /= sum;
    }
}
static void audio_open(void) {
    SDL_AudioSpec want = {.freq = PACE_OUT, .format = AUDIO_S16SYS, .channels = PACE_CH, .samples = PACE_BLOCK};
#ifdef HANDHELD
    want.callback = old_callback();
#endif
#ifdef __SWITCH__
    want.callback = ring_play;
    ring_first = 1;
#endif
    if (dev) SDL_CloseAudioDevice(dev);
    tone.dry = 1;
    if (!taps[0][TAPS / 2 - 1]) taps_make();
    dev = SDL_OpenAudioDevice(*set.audio ? set.audio : 0, 0, &want, 0, 0);
    if (!dev && *set.audio) {                 /* gespeichertes Geraet nicht da: Standardgeraet nehmen */
        fprintf(stderr, "Ton: %s nicht verfuegbar, nehme das Standardgeraet\n", set.audio);
        dev = SDL_OpenAudioDevice(0, 0, &want, 0, 0);
    }
    audio_ok = dev != 0;
    if (!dev) fprintf(stderr, "Ton: %s\n", SDL_GetError()); else SDL_PauseAudioDevice(dev, 0);
}
/* Pause: ausklingen lassen statt abschneiden, ein harter Schnitt knackt */
static void audio_stop(void) {
    if (!dev || tone.dry) return;
    i16 end[256][PACE_CH];
    for (int i = 0; i < 256; i++) for (int c = 0; c < PACE_CH; c++) end[i][c] = tone.last[c] * (255 - i) / 255;
    SDL_QueueAudio(dev, end, sizeof end);
    tone.dry = 1;
}
/* Spiel und Tonkarte gehen nie gleich schnell: die Uhren weichen ab, und am Bildschirm ausgerichtet laeuft ein Spiel mit 59,73 Bildern 60-mal je Sekunde.
   Statt Ton wegzulassen oder Luecken zu fuellen, was beides knackt, wird er unhoerbar gedehnt oder gestaucht, hoechstens um zwei Hundertstel */
static void audio_put(const i16 *in, int n) {
    enum { MOST = 8192 / (PACE_RATE / 1000) * (PACE_OUT / 1000) + 1024 };
    static float x[PACE_CH][8192 + TAPS];       /* die ersten TAPS - 1 Werte sind vom vorigen Mal */
    static i16 y[MOST][PACE_CH];
    if (!dev || n <= 0) return;
    if (n > 8192) n = 8192;
    int queued = SDL_GetQueuedAudioSize(dev) / sizeof *y;
    if (queued > PACE_FILL * 3) {             /* Ausgabe stand still: weglassen, den Anschluss glaettet step */
        for (int c = 0; c < PACE_CH; c++) tone.step[c] = 1e9f;
        return;
    }
    if (!queued || tone.dry) {                /* Anfang oder leergelaufen: erst wieder Vorrat anlegen */
        static const i16 rest[PACE_FILL][PACE_CH];
        if (queued < PACE_FILL) SDL_QueueAudio(dev, rest, (PACE_FILL - queued) * sizeof *rest);
        for (int c = 0; c < PACE_CH; c++) memset(x[c], 0, (TAPS - 1) * sizeof **x);
        memset(tone.last, 0, sizeof tone.last);
        for (int c = 0; c < PACE_CH; c++) tone.step[c] = 0;
        tone.level = queued = PACE_FILL;
        tone.pos = 0; tone.dry = 0;
    }
    tone.level += (queued - tone.level) / 16;
    double off = (tone.level - PACE_FILL) / PACE_FILL, speed = (1 + (off > 1 ? 1 : off < -1 ? -1 : off) * 0.02) * PACE_RATE / PACE_OUT;
    for (int c = 0; c < PACE_CH; c++) for (int i = 0; i < n; i++) x[c][TAPS - 1 + i] = in[i * PACE_CH + c];
    int m = 0;
    for (; tone.pos < n && m < MOST; tone.pos += speed, m++) {
        int i = (int)tone.pos;
        const float *k = taps[(int)((tone.pos - i) * PHASES)];
        for (int c = 0; c < PACE_CH; c++) {
            const float *a = x[c] + i;
            float v = a[0] * k[0] + a[1] * k[1] + a[2] * k[2] + a[3] * k[3] + a[4] * k[4] + a[5] * k[5] + a[6] * k[6] + a[7] * k[7];
            if (TAPS == 16) v += a[8] * k[8] + a[9] * k[9] + a[10] * k[10] + a[11] * k[11] + a[12] * k[12] + a[13] * k[13] + a[14] * k[14] + a[15] * k[15];
            if (tone.step[c] == 1e9f) tone.step[c] = tone.last[c] - v;
            if (tone.step[c]) { v += tone.step[c]; tone.step[c] *= 0.98f; if (fabsf(tone.step[c]) < 1) tone.step[c] = 0; }
            y[m][c] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int)(v + 32768.5f) - 32768;
        }
    }
    tone.pos -= n;
    for (int c = 0; c < PACE_CH; c++) memmove(x[c], x[c] + n, (TAPS - 1) * sizeof **x);
    if (!m) return;
    memcpy(tone.last, y[m - 1], sizeof tone.last);
    SDL_QueueAudio(dev, y, m * sizeof *y);
}
static void audio_frame(int mute) {
    static i16 buf[8192][PACE_CH];
    int n = audio_take(buf[0], PACE_TAKE);
    if (!dev) return;
    if (mute) { audio_stop(); return; }
    int gain = set.volume * set.volume * 256 / 10000 / (starting ? 3 : 1);
    for (int i = 0; i < n; i++) for (int c = 0; c < PACE_CH; c++) buf[i][c] = buf[i][c] * gain >> 8;
    audio_put(buf[0], n);
}
static void audio_tone(void) {
    if (!dev) return;
    static i16 t[PACE_OUT / 3][PACE_CH];
    int n = PACE_OUT / 3;
    for (int i = 0; i < n; i++) {
        float fade = i < 500 ? i / 500.0f : i > n - 2000 ? (n - i) / 2000.0f : 1;
        for (int c = 0; c < PACE_CH; c++) t[i][c] = sinf(i * 6.2831853f * 440 / PACE_OUT) * 9000 * fade * set.volume * set.volume / 10000;
    }
    SDL_ClearQueuedAudio(dev);
    SDL_QueueAudio(dev, t, sizeof t);
    tone.dry = 1;
}
static void audio_drop(void) { static i16 skip[8192 * PACE_CH]; while (audio_take(skip, PACE_TAKE)) {} }

static struct { u64 due, since; int n, off, look, match, hz, vsync; } pace = {.vsync = -1};
/* Passt der Bildschirm auf anderthalb Hundertstel zum Spiel, gibt der Bildwechsel den Takt: jedes Bild steht genau einmal da, nichts ruckelt.
   Sonst (50 Bilder auf 60 Hz, 144 Hz, Netzwerkspiel) gilt die Uhr, und der Bildwechsel verhindert nur zerrissene Bilder */
static void pace_look(SDL_Window *w, SDL_Renderer *r, double fps, int vsync) {
    if (vsync != pace.vsync) { SDL_RenderSetVSync(r, vsync); pace.vsync = vsync; pace.look = 0; pace.off = 0; }
    if (pace.look-- > 0) return;
    pace.look = 60;
    SDL_DisplayMode mode;
    int at = SDL_GetWindowDisplayIndex(w);
    pace.hz = at < 0 || SDL_GetCurrentDisplayMode(at, &mode) ? 0 : mode.refresh_rate;
    pace.match = pace.hz > fps * 0.985 && pace.hz < fps * 1.015;
}
/* Nach dem Zeigen: warten, bis das naechste Bild dran ist. Ergebnis: Rueckstand in Sekunden, negativ: Vorsprung */
static double pace_wait(double fps, int shown, int alone) {
    u64 freq = SDL_GetPerformanceFrequency(), now = SDL_GetPerformanceCounter(), frame = freq / fps;
    int lock = shown && alone && pace.vsync == 1 && pace.match && !pace.off;
    if (!pace.due) pace.due = now;
    if (lock) {
        if (pace.hz < fps) frame = freq / pace.hz;
        frame += frame / 500;
        if (!pace.n++) pace.since = now;
        else if (pace.n > 60) {               /* bremst der Bildwechsel wirklich? Verdeckte Fenster und manche Treiber tun es nicht */
            if (now - pace.since < frame * 58) pace.off = 300;
            pace.n = 0;
        }
    } else { pace.n = 0; if (pace.off) pace.off--; }
    pace.due += frame;
    double late = ((double)now - (double)pace.due) / freq;
    if (late > 0.2) pace.due = now;           /* zu weit zurueck: nicht nachholen */
    if (lock) { if (pace.due > now + frame) pace.due = now + frame; return late; }
    while ((now = SDL_GetPerformanceCounter()) < pace.due) SDL_Delay((pace.due - now) * 1000 / freq > 1 ? (pace.due - now) * 1000 / freq - 1 : 0);
    return late;
}

/* Vergleichslauf mit libmgba: mgba_ref spiel.gba BILDER ALLE ORDNER [SKRIPT] [EWRAM-Abbild] [Ton, roh 16 Bit Stereo]
   Bau: gcc -include mgba/flags.h -DENABLE_DIRECTORIES tools/mgba_ref.c -lmgba -o mgba_ref */
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <mgba/core/serialize.h>
#include <mgba-util/audio-buffer.h>
#include <mgba-util/vfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
static void quiet(struct mLogger *l, int c, enum mLogLevel v, const char *f, va_list a) { (void)l; (void)c; (void)v; (void)f; (void)a; }
static const char *const names[10] = {"a", "b", "select", "start", "right", "left", "up", "down", "r", "l"};
int main(int argc, char **argv) {
    if (argc < 5) return 2;
    static struct mLogger log = {.log = quiet};
    mLogSetDefaultLogger(&log);
    struct mCore *core = mCoreFind(argv[1]);
    if (!core) return 1;
    core->init(core);
    mCoreInitConfig(core, 0);
    mCoreConfigSetDefaultIntValue(&core->config, "skipBios", 1);
    mCoreConfigSetDefaultIntValue(&core->config, "useBios", 0);
    mCoreConfigSetDefaultIntValue(&core->config, "volume", 0x100);
    mCoreLoadConfig(core);
    unsigned w = 240, h = 160;
    mColor *px = calloc(w * h, sizeof *px);
    core->setVideoBuffer(core, px, w);
    core->setAudioBufferSize(core, 4096);
    if (!mCoreLoadFile(core, argv[1])) return 1;
    core->reset(core);
    int frames = atoi(argv[2]), every = atoi(argv[3]);
    static unsigned short keys[200000];
    if (argc > 5) {
        FILE *f = fopen(argv[5], "r");
        char row[256];
        int last = 0; unsigned short k = 0;
        while (f && fgets(row, sizeof row, f)) {
            char *p; int n = strtoul(row, &p, 10), tap = 0;
            if (p == row) continue;
            for (; last < n && last < 200000; last++) keys[last] = k;
            k = 0;
            for (char *t = strtok(p, " \n"); t; t = strtok(0, " \n")) { if (!strcmp(t, "tap")) tap = 1; for (int i = 0; i < 10; i++) if (!strcmp(t, names[i])) k |= 1 << i; }
            if (tap) { for (; last < n + 4 && last < 200000; last++) keys[last] = k; k = 0; }
        }
        for (; last < 200000; last++) keys[last] = k;
    }
    FILE *snd = argc > 7 ? fopen(argv[7], "wb") : 0;
    for (int i = 0; i < frames; i++) {
        core->setKeys(core, keys[i]);
        core->runFrame(core);
        static int16_t buf[8192];
        size_t n = mAudioBufferRead(core->getAudioBuffer(core), buf, 4096);
        if (snd) fwrite(buf, 4, n, snd);
        if ((i + 1) % every) continue;
        char name[1000];
        snprintf(name, sizeof name, "%s/%06d.ppm", argv[4], i + 1);
        FILE *f = fopen(name, "wb");
        fprintf(f, "P6\n240 160\n255\n");
        for (unsigned j = 0; j < w * h; j++) { unsigned c = px[j]; unsigned char b[3] = {c, c >> 8, c >> 16}; fwrite(b, 1, 3, f); }
        fclose(f);
    }
    if (snd) { fclose(snd); fprintf(stderr, "Rate %u\n", core->audioSampleRate(core)); }
    if (argc > 6) { FILE *f = fopen(argv[6], "wb"); for (unsigned a = 0x02000000; a < 0x02040000; a++) fputc(core->busRead8(core, a), f); fclose(f); }
    return 0;
}

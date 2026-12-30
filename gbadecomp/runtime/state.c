/* Speicherstand: der ganze Zustand steckt in einer Struktur */
#include <stdlib.h>
#include "gba.h"
#include "recomp.h"
void gpio_show(void);
typedef struct { char magic[8]; u64 id; u32 size, pad; } Head;
int state_save(const char *path) {
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    Head h = {"GBASTAT1", rom_id(), sizeof m, 0};
    int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(&m, sizeof m, 1, f) == 1;
    ok &= !fclose(f);
    return ok && !rename(tmp, path);
}
int state_load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    Head h;
    Machine *n = malloc(sizeof m);
    int ok = n && fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, "GBASTAT1", 8) && h.id == rom_id() && h.size == sizeof m && fread(n, sizeof m, 1, f) == 1;
    fclose(f);
    if (ok) { m = *n; m.save_dirty = 1; costs_update(); recomp_flush(); gpio_show(); }
    free(n);
    return ok;
}

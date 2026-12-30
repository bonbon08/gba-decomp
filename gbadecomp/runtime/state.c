/* Speicherstand: der ganze Zustand steckt in einer Struktur */
#include <stdlib.h>
#include "gba.h"
#include "platform.h"
#include "recomp.h"
void gpio_show(void);
typedef struct { char magic[8]; u64 id; u32 size, pad; } Head;
int state_pack(u8 **out, size_t *n) {
    Head h = {"GBASTAT1", rom_id(), sizeof m, 0};
    if (!(*out = malloc(*n = sizeof h + sizeof m))) return 0;
    memcpy(*out, &h, sizeof h); memcpy(*out + sizeof h, &m, sizeof m);
    return 1;
}
int state_fits(const u8 *d, size_t n) {
    Head h;
    if (n != sizeof h + sizeof m) return 0;
    memcpy(&h, d, sizeof h);
    return !memcmp(h.magic, "GBASTAT1", 8) && h.id == rom_id() && h.size == sizeof m;
}
int state_unpack(const u8 *d, size_t n) {
    if (!state_fits(d, n)) return 0;
    memcpy(&m, d + sizeof(Head), sizeof m);
    m.save_dirty = 1;
    costs_update(); recomp_flush(); gpio_show();
    return 1;
}
int state_save(const char *path) {
    char tmp[1300];
    u8 *d;
    size_t n;
    snprintf(tmp, sizeof tmp, "%s.neu", path);
    if (!state_pack(&d, &n)) return 0;
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(d, n, 1, f) == 1;
    if (f) ok &= !fclose(f);
    free(d);
    return ok && !file_replace(tmp, path);
}
int state_load(const char *path) {
    size_t n;
    u8 *d = res_read(path, &n);
    int ok = d && state_unpack(d, n);
    free(d);
    return ok;
}

/* Aufzeichnung der Bewegungen: was am GBA dazugehoert. Der Speicherstand enthaelt alles bis auf die Zaehler des Profils */
#include <stdlib.h>
#include <sys/stat.h>
#include "link.h"
#include "net.h"
#include "profile.h"
#include "record.h"
const double rec_rate = (double)CLOCK / FRAME_CYCLES;
u64 rec_game(void) { return rom_id(); }
u64 rec_build(void) { return net_id(); }
int rec_folder(char *out, size_t max) {
    if (!data_dir()) return 0;
    int n = snprintf(out, max, "%s/aufnahmen", data_dir());
    mkdir(out, 0755);
    snprintf(out + n, max - n, "/%s", save_base());
    return 1;
}
int rec_pack(u8 **out, size_t *n) {
    int rules[PROFILE_COUNTERS];
    u8 *d;
    size_t k;
    if (!state_pack(&d, &k)) return 0;
    profile_counters(rules, 0);
    if (!(*out = malloc(*n = sizeof rules + k))) { free(d); return 0; }
    memcpy(*out, rules, sizeof rules); memcpy(*out + sizeof rules, d, k);
    free(d);
    return 1;
}
int rec_unpack(const u8 *d, size_t n, int foreign) {
    int rules[PROFILE_COUNTERS];
    if (n < sizeof rules || !state_fits(d + sizeof rules, n - sizeof rules)) return 0;
    if (foreign) save_mine(0);               /* der Spielstand auf der Platte bleibt unberuehrt */
    memcpy(rules, d, sizeof rules);
    if (!state_unpack(d + sizeof rules, n - sizeof rules)) return 0;
    profile_counters(rules, 1);
    return 1;
}
int rec_input_get(u8 *v) { v[0] = m.keys; v[1] = m.keys >> 8; return 2; }
void rec_input_set(const u8 *v) { m.keys = v[0] | v[1] << 8; }
u64 rec_hash(void) {
    u64 t = NOW(), h = rec_sum(m.cpu.r, 15 * 4, rec_sum(&m.cpu.pc, 4, rec_sum(&t, 8, 1)));
    return rec_sum(m.iwram, sizeof m.iwram, rec_sum(m.ewram, sizeof m.ewram, h));
}

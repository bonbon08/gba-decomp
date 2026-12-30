/* Spielprofil: Name, Bedienhinweis und Dinge, die von selbst geschehen. Regeln gelten, solange an der Adresse die genannten Bytes stehen. */
#include "gba.h"
#include "profile.h"
enum { R_HINT, R_PRESS, RULES = 16 };
static struct { int kind, n, key, wait, count, hold; u32 at; u8 bytes[16]; char text[200]; } rule[RULES];
static int n_rules, hint = -1;
Game game;
u16 auto_keys;

static int line_ok(char *s) {
    char hex[40], what[20], kind[12];
    int used = 0, i = n_rules;
    unsigned at;
    if (!strncmp(s, "name ", 5)) { snprintf(game.name, sizeof game.name, "%s", s + 5); return 1; }
    if (!strncmp(s, "info ", 5)) { snprintf(game.info, sizeof game.info, "%s", s + 5); return 1; }
    if (!strncmp(s, "id ", 3)) return 1;                          /* Kennung: wertet nur port.py aus */
    if (n_rules == RULES || sscanf(s, "%11s %x %39s %n", kind, &at, hex, &used) != 3 || !used) return 0;
    rule[i].at = at;
    for (unsigned b; rule[i].n < 16 && sscanf(hex + rule[i].n * 2, "%2x", &b) == 1; ) rule[i].bytes[rule[i].n++] = b;
    if (!rule[i].n || !ram_at(at, rule[i].n)) return 0;
    if (!strcmp(kind, "hint")) { rule[i].kind = R_HINT; snprintf(rule[i].text, sizeof rule[i].text, "%s", s + used); }
    else if (!strcmp(kind, "press") && sscanf(s + used, "%19s %d", what, &rule[i].wait) == 2) {
        rule[i].kind = R_PRESS;
        if ((rule[i].key = key_number(what)) < 0) return 0;
    } else return 0;
    n_rules++;
    return 1;
}
int profile_load(const char *path) {
    FILE *f = res_open(path, "r");
    if (!f) return 0;
    char s[400];
    int ok = 1;
    while (fgets(s, sizeof s, f)) {
        s[strcspn(s, "\r\n")] = 0;
        if (!*s || *s == '#') continue;
        if (!line_ok(s)) { fprintf(stderr, "%s: unverstaendliche Zeile: %s\n", path, s); ok = 0; }
    }
    fclose(f);
    return ok;
}
void profile_reset(void) {
    for (int i = 0; i < n_rules; i++) rule[i].count = rule[i].hold = 0;
    hint = -1; auto_keys = 0;
}
void profile_counters(int *v, int set) {
    for (int i = 0; i < RULES; i++) if (set) rule[i].count = v[i * 2], rule[i].hold = v[i * 2 + 1]; else v[i * 2] = rule[i].count, v[i * 2 + 1] = rule[i].hold;
    if (set) auto_keys = v[32]; else v[32] = auto_keys;
}
void profile_frame(void) {
    auto_keys = 0;
    hint = -1;
    for (int i = 0; i < n_rules; i++) {
        int there = !memcmp(ram_at(rule[i].at, rule[i].n), rule[i].bytes, rule[i].n);
        if (rule[i].kind == R_HINT) { if (there) hint = i; continue; }
        if (rule[i].hold) { rule[i].hold--; auto_keys |= 1 << rule[i].key; continue; }
        if (!there) { rule[i].count = 0; continue; }
        if (++rule[i].count >= rule[i].wait) { rule[i].count = 0; rule[i].hold = 6; }
    }
}
const char *profile_hint(void) { return hint >= 0 ? rule[hint].text : 0; }

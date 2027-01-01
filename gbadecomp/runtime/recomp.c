/* Verteiler: waehlt je Adresse uebersetzten Code oder den Interpreter und schreibt mit, was noch fehlt */
#include <stdlib.h>
#include "cpu.h"
#include "recomp.h"
void gpio_show(void);
enum { UNKNOWN, VALID, STALE };
int use_translated = 1;
u64 n_interp, n_native, t_interp, t_idle;
u32 *interp_count;                      /* --stats, je Halbwort: Modul, dahinter IWRAM und EWRAM */
static Chunk *all;                      /* eingebaute Stuecke und dazugelernte */
static Entry *enter;
static int n_all, n_enter;
static u8 *state;
static i32 *next;                       /* Einsprung + 1; mehrere Fassungen je Adresse sind verkettet */
static i32 *rom_page[8192], first_iw[0x4000], first_ew[0x20000];
static i32 page_first[128 + 1024];      /* Seiten zu 256 Byte: IWRAM, dann EWRAM */
static struct { i32 chunk, next; } *page_list;
static int n_pages, room_all, room_pages;       /* belegt, Platz */

/* Zuletzt gefundene Einspruenge: spart die Suche ueber fuenf Tabellen */
enum { QUICK = 512 };
static struct { u32 key, at; void (*fn)(Cpu *, u32); const u8 *state; } quick[QUICK];

static i32 *slot(u32 a, int make) {
    switch (a >> 24) {
    case 2: return &first_ew[(a & 0x3FFFF) >> 1];
    case 3: return &first_iw[(a & 0x7FFF) >> 1];
    case 8: case 9: {
        i32 **p = &rom_page[(a & 0x1FFFFFF) >> 12];
        if (!*p) { if (!make) return 0; *p = calloc(2048, 4); }
        return &(*p)[(a & 0xFFF) >> 1];
    }
    }
    return 0;
}
static int page_of(u32 a) { return a >> 24 == 3 ? (a & 0x7FFF) >> 8 : 128 + ((a & 0x3FFFF) >> 8); }
static u8 *mark(u32 a) { return a >> 24 == 3 ? &code_iw[(a & 0x7FFF) >> 1] : &code_ew[(a & 0x3FFFF) >> 1]; }
static const u8 *ram_here(u32 a) { return a >> 24 == 3 ? m.iwram + (a & 0x7FFF) : m.ewram + (a & 0x3FFFF); }

int recomp_add(const Chunk *c, int nc, const Entry *e, int ne) {
    for (int i = 0; i < ne; i++) if ((int)e[i].chunk >= nc) return 0;
    all = realloc(all, (n_all + nc + 1) * sizeof *all);
    enter = realloc(enter, (n_enter + ne + 1) * sizeof *enter);
    memcpy(all + n_all, c, nc * sizeof *c);
    for (int i = 0; i < ne; i++) enter[n_enter + i] = (Entry){e[i].addr, e[i].chunk + n_all, e[i].at};
    n_all += nc; n_enter += ne;
    return 1;
}
static void page_add(int chunk, int p) { page_list[++n_pages].chunk = chunk; page_list[n_pages].next = page_first[p]; page_first[p] = n_pages; }
void recomp_init(void) {
    int refs = 0;
    n_pages = 0;
    if (!all) recomp_add(chunks, n_chunks, entries, n_entries);
    free(state); free(next); free(page_list);
    memset(quick, 0, sizeof quick);
    memset(first_iw, 0, sizeof first_iw); memset(first_ew, 0, sizeof first_ew); memset(page_first, 0, sizeof page_first);
    for (int i = 0; i < 8192; i++) if (rom_page[i]) memset(rom_page[i], 0, 2048 * 4);
    state = calloc(n_all + 1, 1);
    next = calloc(n_enter + 1, sizeof *next);
    for (int i = n_enter - 1; i >= 0; i--) { i32 *s = slot(enter[i].addr & ~1u, 1); next[i] = *s; *s = i + 1; }
    for (int i = 0; i < n_all; i++) if (all[i].bytes) refs += page_of(all[i].end - 1) - page_of(all[i].start) + 1;
    page_list = calloc(refs + 1, sizeof *page_list);
    for (int i = 0; i < n_all; i++) {
        if (!all[i].bytes) { state[i] = VALID; continue; }
        for (u32 a = all[i].start; a < all[i].end; a += 2) *mark(a) |= 1;
        for (int p = page_of(all[i].start); p <= page_of(all[i].end - 1); p++) { page_add(i, p); }
    }
    room_all = 0; room_pages = refs;
}
int recomp_one(Chunk k, u32 addr) {
    i32 *s = slot(addr & ~1u, 1);
    int refs = k.bytes ? page_of(k.end - 1) - page_of(k.start) + 1 : 0;
    if (!s) return 0;
    if (n_all + 1 >= room_all || n_enter + 1 >= room_all) {     /* gleich fuer viele Platz schaffen */
        int more = (n_all > n_enter ? n_all : n_enter) + 2048;
        void *a = realloc(all, (more + 1) * sizeof *all); if (a) all = a;
        void *b = realloc(enter, (more + 1) * sizeof *enter); if (b) enter = b;
        void *c = realloc(state, more + 1); if (c) state = c;
        void *d = realloc(next, (more + 1) * sizeof *next); if (d) next = d;
        memset(quick, 0, sizeof quick);
        if (!a || !b || !c || !d) return 0;
        room_all = more;
    }
    if (n_pages + refs > room_pages) {
        void *a = realloc(page_list, (n_pages + refs + 2049) * sizeof *page_list);
        if (!a) return 0;
        page_list = a; room_pages = n_pages + refs + 2048;
    }
    all[n_all] = k; state[n_all] = VALID;
    enter[n_enter] = (Entry){addr, n_all, 0};
    next[n_enter] = *s; *s = n_enter + 1;
    if (k.bytes) {
        for (u32 a = k.start; a < k.end; a += 2) *mark(a) |= 1;
        for (int p = page_of(k.start); p <= page_of(k.end - 1); p++) page_add(n_all, p);
    }
    n_all++; n_enter++;
    return 1;
}
/* Was das Programm schon enthaelt, fuer nachbau.py: Einspruenge ins Modul */
int recomp_describe(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    for (int i = 0; i < n_entries; i++) if (entries[i].addr >> 25 == 4) fwrite(&entries[i].addr, 4, 1, f);
    return !fclose(f);
}
static int rom_changed;
void recomp_rom_changed(u32 a, u32 n) {
    enum { REACH = 4096 + 8 };          /* so weit liegen Konstanten hoechstens vom Befehl, der sie laedt */
    rom_changed = 1;
    for (int i = 0; i < n_all; i++) if (!all[i].bytes && all[i].start < a + n + REACH && all[i].end + REACH > a) state[i] = STALE;
}
void recomp_flush(void) { for (int i = 0; i < n_all; i++) if (all[i].bytes) state[i] = UNKNOWN; }
static int check(int i) {
    const Chunk *k = &all[i];
    return state[i] = memcmp(ram_here(k->start), k->bytes, k->end - k->start) ? STALE : VALID;
}

/* --- Protokoll: Einspruenge ohne Uebersetzung; aus dem RAM dazu die Umgebung, denn dort wechselt der Code --- */
typedef struct { u32 pc, base, len; } Image;
static u8 *seen_rom, *seen_ram;         /* je Halbwort; Bit 0 ARM, Bit 1 Thumb; seen_ram: dahinter Zahl der Fassungen */
static FILE *images;
static u32 ram_index(u32 a) { return a >> 24 == 3 ? (a & 0x7FFF) >> 1 : 0x4000 + ((a & 0x3FFFF) >> 1); }
int trace_count, trace_most = 96 << 20;
void trace_start(void) { seen_rom = calloc(0x1000000, 1); seen_ram = calloc(0x24000, 1); images = tmpfile(); }
static void trace(Cpu *c) {
    u32 a = c->pc, bit = 1u << c->t;
    if (a >> 25 == 4) { u8 *s = &seen_rom[(a & 0x1FFFFFF) >> 1]; if (!(*s & bit) && !rom_changed) { *s |= bit; trace_count++; } return; }
    if (a >> 24 != 2 && a >> 24 != 3) return;
    u8 *s = &seen_ram[ram_index(a)];
    if (*s & bit || *s >> 2 >= 24 || !images || ftell(images) > trace_most) return;
    *s = (*s | bit) + 4;
    trace_count++;
    u32 lo = a >> 24 << 24, hi = lo + (a >> 24 == 3 ? 0x8000 : 0x40000), at = lo | (a & (hi - lo - 1)), from = at - lo > 0x400 ? (at - 0x400) & ~3u : lo, to = at + 0xC00 < hi ? at + 0xC00 : hi;
    Image h = {at | c->t, from, to - from};
    fwrite(&h, sizeof h, 1, images); fwrite(ram_here(from), h.len, 1, images);
}
int trace_save(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    for (u32 i = 0; i < 0x1000000; i++) for (int t = 0; t < 2; t++) if (seen_rom[i] >> t & 1) fprintf(f, "%x %d\n", 0x08000000 + i * 2, t);
    char name[1200];
    snprintf(name, sizeof name, "%s", path);
    char *dot = strrchr(name, '.');
    if (images && dot && !strcmp(dot, ".txt")) {
        strcpy(dot, ".ram");
        FILE *o = fopen(name, "wb");
        static u8 buf[1 << 16];
        size_t n;
        rewind(images);
        while (o && (n = fread(buf, 1, sizeof buf, images))) fwrite(buf, 1, n, o);
        fseek(images, 0, SEEK_END);
        if (!o || fclose(o)) return 0;
    }
    return !fclose(f);
}

void code_written(u32 a, u32 n) {
    for (u32 b = a; b < a + n; b += 2) {
        u8 *k = mark(b);
        if (!*k) continue;
        if (*k & 2) {                   /* mitgeschriebener Code: neue Fassung wieder aufnehmen */
            *k &= ~2;
            u32 i = ram_index(b), from = i > 0x100 ? i - 0x100 : 0;
            if (seen_ram) for (u32 j = from; j <= i; j++) seen_ram[j] &= ~3;
        }
        if (*k & 1) for (i32 l = page_first[page_of(b)]; l; l = page_list[l].next) {
            const Chunk *q = &all[page_list[l].chunk];
            if (b >= q->start && b < q->end) state[page_list[l].chunk] = UNKNOWN;
        }
    }
    force();                            /* der laufende Code koennte selbst betroffen sein */
}

static void interpret(Cpu *c) {
    i32 was = c->left;
    u32 region = c->pc >> 24;
    int note = seen_ram && (region == 2 || region == 3);
    u64 before = NOW();
    (void)was;
    c->jumped = 0;
    do {
        u32 pc = c->pc;
        n_interp++;
        if (UNLIKELY(interp_count != 0)) interp_count[region >= 8 ? (pc & 0x1FFFFFF) >> 1 : 0x1000000 + ram_index(pc)]++;
        if (UNLIKELY(note)) { *mark(pc) |= 2; if (!c->t) *mark(pc + 2) |= 2; }
        c->left -= c->fs;
        if (c->t) { thumb_exec(c, rd16(pc)); if (!c->jumped) c->pc = pc + 2; }
        else { arm_exec(c, rd32(pc)); if (!c->jumped) c->pc = pc + 4; }
        if (UNLIKELY(c->pc >> 24 != region) && !c->jumped) break;
    } while (!c->jumped);
    t_interp += NOW() - before;
}

void run_frame(void) {
    Cpu *c = &m.cpu;
    m.frame_done = 0;
    for (;;) {
        if (c->fall) c->fall = 0;       /* nur ins naechste Stueck weitergelaufen: kein Sprung, also keine Ereignisse */
        else {
            if (c->left <= 0) { events(); if (m.frame_done) return; }
            if (UNLIKELY(m.halt | m.crashed)) { if (c->left > 0) t_idle += c->left; c->left = 0; continue; }
            if (UNLIKELY(m.irq_line) && !c->i) irq_enter(c);
        }
        u32 pc = c->pc;
        if (UNLIKELY(pc < 0x4000)) { bios_step(c); continue; }
        code_region(c);
        if (LIKELY(use_translated)) {
        again:;
            u32 key = pc | c->t, h = (pc >> 1 ^ pc >> 10) % QUICK;
            if (LIKELY(quick[h].key == key && *quick[h].state == VALID)) { n_native++; quick[h].fn(c, quick[h].at); continue; }
            i32 *s = slot(pc, 0), e = s ? *s : 0;
            for (u32 want = pc | c->t; e; e = next[e - 1]) {
                const Entry *q = &enter[e - 1];
                if ((q->addr & 0x1FFFFFF) != (want & 0x1FFFFFF)) continue;
                if (state[q->chunk] == VALID || (state[q->chunk] == UNKNOWN && check(q->chunk) == VALID)) break;
            }
            if (e) {
                const Entry *q = &enter[e - 1];
                quick[h].key = key; quick[h].at = q->at; quick[h].fn = all[q->chunk].fn; quick[h].state = &state[q->chunk];
                n_native++; quick[h].fn(c, quick[h].at); continue;
            }
        }
        if (UNLIKELY(!(0x3F6C >> (pc >> 24) & 1) || pc >> 28)) {
            fprintf(stderr, "Sprung ins Leere nach %08x\n", pc);
            m.crashed = 1; continue;
        }
        if (jit_on && use_translated && jit_try(c)) goto again;
        if (seen_rom) trace(c);
        interpret(c);
    }
}
/* --verify N: jedes N-te Bild zweimal, einmal uebersetzt und einmal mit dem Interpreter */
int verify_every;
static u32 n_verified, n_wrong;
static Machine before, after;
static void plain(Machine *k) { k->cpu.jumped = k->cpu.fall = k->cpu.fs = k->cpu.fj = k->cpu.lit = k->cpu.rom = 0; }
void run_frame_verified(void) {
    static u32 n;
    if (!verify_every || n++ % verify_every) { run_frame(); return; }
    u32 spot = ~0u;
    u64 keep[4] = {n_interp, n_native, t_interp, t_idle};
    audio_undo(&spot);
    before = m;
    use_translated = 0;
    run_frame();
    after = m;
    m = before;
    use_translated = 1;
    n_interp = keep[0]; n_native = keep[1]; t_interp = keep[2]; t_idle = keep[3];
    audio_undo(&spot);
    costs_update(); recomp_flush(); gpio_show();
    run_frame();
    before = m;
    plain(&before); plain(&after);
    n_verified++;
    if (memcmp(&before, &after, sizeof m)) { if (!n_wrong++) fprintf(stderr, "Bild %u weicht ab\n", m.frame); }
}
int verify_result(void) {
    if (verify_every) printf("Geprueft: %u Bilder, %u Abweichungen\n", n_verified, n_wrong);
    return !n_wrong;
}
void stats_print(void) {
    for (int k = 0; interp_count && k < 25; k++) {
        u32 best = 0;
        for (u32 a = 0; a < 0x1024000; a++) if (interp_count[a] > interp_count[best]) best = a;
        if (!interp_count[best]) break;
        u32 at = best < 0x1000000 ? 0x08000000 + best * 2 : best < 0x1004000 ? 0x03000000 + (best - 0x1000000) * 2 : 0x02000000 + (best - 0x1004000) * 2;
        printf("%08x %u\n", at, interp_count[best]);
        interp_count[best] = 0;
    }
}

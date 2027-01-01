/* Speicher und Zugriffszeiten */
#include <stdlib.h>
#include "cpu.h"
#include "recomp.h"
Machine m;
u8 *rom;
u32 rom_size;
u8 code_iw[0x4000], code_ew[0x20000];

/* Takte je Bereich, getrennt nach Art; [1]: der laufende Code liegt im Modul */
enum { L16, L32, S16, S32, Q32, KINDS };
static i8 cost[2][KINDS][16];
static const i8 (*costs)[16] = cost[0];         /* die Haelfte fuer den laufenden Code */
static i8 fetch_s[2][16], fetch_j[2][16];       /* [Thumb] */
void costs_update(void) {
    static const int first[4] = {4, 3, 2, 8};
    u16 w = m.io[0x102];
    int n16[16], s16[16], wide[16], pre = w >> 14 & 1;
    for (int i = 0; i < 16; i++) { n16[i] = s16[i] = 1; wide[i] = 0; }
    n16[2] = s16[2] = 3; wide[2] = 1;
    wide[5] = wide[6] = 1;
    n16[8] = n16[9] = 1 + first[w >> 2 & 3]; s16[8] = s16[9] = w >> 4 & 1 ? 2 : 3;
    n16[10] = n16[11] = 1 + first[w >> 5 & 3]; s16[10] = s16[11] = w >> 7 & 1 ? 2 : 5;
    n16[12] = n16[13] = 1 + first[w >> 8 & 3]; s16[12] = s16[13] = w >> 10 & 1 ? 2 : 9;
    for (int i = 8; i < 14; i++) wide[i] = 1;
    n16[14] = n16[15] = s16[14] = s16[15] = 1 + first[w & 3];
    for (int r = 0; r < 16; r++) {
        int n32 = wide[r] ? n16[r] + s16[r] : n16[r], s32 = wide[r] ? 2 * s16[r] : s16[r];
        fetch_s[1][r] = s16[r]; fetch_j[1][r] = n16[r] + s16[r];
        fetch_s[0][r] = s32; fetch_j[0][r] = n32 + s32;
        int k[KINDS] = {n16[r] + 1, n32 + 1, n16[r], n32, s32};
        for (int i = 0; i < KINDS; i++) {
            cost[0][i][r] = k[i];
            /* Code im Modul: ohne Vorgriff faengt das Lesen danach neu an, mit Vorgriff laeuft es waehrend des Zugriffs weiter */
            int again = i == Q32 ? 0 : n16[8] - s16[8];
            cost[1][i][r] = r >= 8 && r < 14 ? k[i] + again : pre ? k[i] - k[i] / s16[8] * (s16[8] - 1) : k[i] + again;
        }
    }
}
void code_region(Cpu *c) {
    u32 r = c->pc >> 24 & 15;
    c->rom = r >= 8 && r < 14; costs = cost[c->rom];
    c->fs = fetch_s[c->t][r]; c->fj = fetch_j[c->t][r]; c->lit = cost[c->rom][L32][r];
}
i32 access_cost(u32 a, int wide, int seq) { (void)wide; return cost[m.cpu.rom][seq ? Q32 : S32][a >> 24 & 15]; }
#define COST(k) (c->left -= costs[k][a >> 24 & 15])
u32 pal_dirty = ~0u, oam_dirty = 1, time_read;

static inline u32 vram_at(u32 a) { a &= 0x1FFFF; return a >= 0x18000 ? a - 0x8000 : a; }
#define G16(p) (*(u16 *)(p))
#define G32(p) (*(u32 *)(p))
static int is_eeprom(u32 a) { time_read = 1; return a >> 24 == 13 && m.save_type == SAVE_EEPROM && (rom_size <= 0x1000000 || (a & 0xFFFFFF) >= 0xFFFF00); }

u32 rd32(u32 a) {
    a &= ~3u;
    switch (a >> 24) {
    case 0: return a < 0x4000 ? m.bios_word : 0;
    case 2: return G32(m.ewram + (a & 0x3FFFC));
    case 3: return G32(m.iwram + (a & 0x7FFC));
    case 4: return io_read(a) | io_read(a + 2) << 16;
    case 5: return G32(m.pal + (a & 0x3FC));
    case 6: return G32(m.vram + vram_at(a));
    case 7: return G32(m.oam + (a & 0x3FC));
    case 13: if (is_eeprom(a)) return eeprom_read();        /* faellt durch */
    case 8: case 9: case 10: case 11: case 12: return G32(rom + (a & 0x1FFFFFC));
    case 14: case 15: time_read = 1; return save_read(a) * 0x01010101u;
    default: return 0;
    }
}
u32 rd16(u32 a) {
    a &= ~1u;
    switch (a >> 24) {
    case 0: return a < 0x4000 ? m.bios_word >> (a & 2) * 8 & 0xFFFF : 0;
    case 2: return G16(m.ewram + (a & 0x3FFFE));
    case 3: return G16(m.iwram + (a & 0x7FFE));
    case 4: return io_read(a);
    case 5: return G16(m.pal + (a & 0x3FE));
    case 6: return G16(m.vram + vram_at(a));
    case 7: return G16(m.oam + (a & 0x3FE));
    case 13: if (is_eeprom(a)) return eeprom_read();        /* faellt durch */
    case 8: case 9: case 10: case 11: case 12: return G16(rom + (a & 0x1FFFFFE));
    case 14: case 15: time_read = 1; return save_read(a) * 0x0101;
    default: return 0;
    }
}
u32 rd8(u32 a) {
    if (a >> 25 == 7) { time_read = 1; return save_read(a); }
    return rd16(a) >> (a & 1) * 8 & 255;
}
void wr32(u32 a, u32 v) {
    u32 o;
    a &= ~3u;
    switch (a >> 24) {
    case 2: o = a & 0x3FFFC; if (UNLIKELY(G16(code_ew + (o >> 1)))) code_written(0x02000000 | o, 4); G32(m.ewram + o) = v; return;
    case 3: o = a & 0x7FFC; if (UNLIKELY(G16(code_iw + (o >> 1)))) code_written(0x03000000 | o, 4); G32(m.iwram + o) = v; return;
    case 5: G32(m.pal + (a & 0x3FC)) = v; pal_dirty |= 1u << (a >> 5 & 31); return;
    case 6: G32(m.vram + vram_at(a)) = v; return;
    case 7: G32(m.oam + (a & 0x3FC)) = v; oam_dirty = 1; return;
    case 14: case 15: save_write(a, v & 255); return;
    default: wr16(a, v & 0xFFFF); wr16(a + 2, v >> 16);
    }
}
void wr16(u32 a, u32 v) {
    u32 o;
    a &= ~1u;
    switch (a >> 24) {
    case 2: o = a & 0x3FFFE; if (UNLIKELY(code_ew[o >> 1])) code_written(0x02000000 | o, 2); G16(m.ewram + o) = v; return;
    case 3: o = a & 0x7FFE; if (UNLIKELY(code_iw[o >> 1])) code_written(0x03000000 | o, 2); G16(m.iwram + o) = v; return;
    case 4: io_write(a, v & 0xFFFF); return;
    case 5: G16(m.pal + (a & 0x3FE)) = v; pal_dirty |= 1u << (a >> 5 & 31); return;
    case 6: G16(m.vram + vram_at(a)) = v; return;
    case 7: G16(m.oam + (a & 0x3FE)) = v; oam_dirty = 1; return;
    case 8: if (a >= 0x080000C4 && a <= 0x080000C8) gpio_write(a, v & 0xFFFF); return;
    case 13: if (is_eeprom(a)) eeprom_write(v & 1); return;
    case 14: case 15: save_write(a, v & 255); return;
    }
}
void wr8(u32 a, u32 v) {
    u32 o;
    v &= 255;
    switch (a >> 24) {
    case 2: o = a & 0x3FFFF; if (UNLIKELY(code_ew[o >> 1])) code_written(0x02000000 | (o & ~1u), 2); m.ewram[o] = v; return;
    case 3: o = a & 0x7FFF; if (UNLIKELY(code_iw[o >> 1])) code_written(0x03000000 | (o & ~1u), 2); m.iwram[o] = v; return;
    case 4: {
        u32 r = a & 0xFFFFFE;
        if (r >= 0x60 && r < 0xA8) { apu_write(a & 0xFFFFFF, v | 0x10000); return; }
        if ((a & 0xFFFFFF) == 0x301) { m.halt = 1; m.io[0x180] = 1; force(); return; }
        if (r >= 0x400) return;
        u32 old = r == 0x202 ? 0 : m.io[r >> 1];                /* IF: nur die geschriebene Haelfte loescht */
        io_write(a & ~1u, a & 1 ? (old & 255) | v << 8 : (old & 0xFF00) | v);
        return;
    }
    case 5: G16(m.pal + (a & 0x3FE)) = v * 0x101; pal_dirty |= 1u << (a >> 5 & 31); return;
    case 6: o = vram_at(a & ~1u); if (o < ((m.io[0] & 7) >= 3 ? 0x14000u : 0x10000u)) G16(m.vram + o) = v * 0x101; return;
    case 14: case 15: save_write(a, v); return;
    }
}

u32 ld32(Cpu *c, u32 a) {
    COST(L32);
    u32 v = a >> 24 == 3 ? G32(m.iwram + (a & 0x7FFC)) : a >> 24 == 8 ? G32(rom + (a & 0xFFFFFC)) : rd32(a);
    return a & 3 ? ror(v, (a & 3) * 8) : v;
}
/* Arbeitsspeicher und Modul ohne Umweg, alles andere ueber rd16 und wr16 */
static inline u32 half(u32 a) {
    u32 k = a >> 24;
    return k == 2 ? G16(m.ewram + (a & 0x3FFFE)) : k == 3 ? G16(m.iwram + (a & 0x7FFE)) : k == 8 ? G16(rom + (a & 0xFFFFFE)) : rd16(a);
}
static inline u32 byte(u32 a) {
    u32 k = a >> 24;
    return k == 2 ? m.ewram[a & 0x3FFFF] : k == 3 ? m.iwram[a & 0x7FFF] : k == 8 ? rom[a & 0xFFFFFF] : rd8(a);
}
u32 ld16(Cpu *c, u32 a) { COST(L16); u32 v = half(a); return a & 1 ? ror(v, 8) : v; }
u32 ld8(Cpu *c, u32 a) { COST(L16); return byte(a); }
u32 lds16(Cpu *c, u32 a) { COST(L16); return a & 1 ? (u32)(i32)(i8)byte(a) : (u32)(i32)(i16)half(a); }
u32 lds8(Cpu *c, u32 a) { COST(L16); return (u32)(i32)(i8)byte(a); }
void st32(Cpu *c, u32 a, u32 v) {
    COST(S32);
    if (a >> 24 == 3 && !G16(code_iw + ((a & 0x7FFC) >> 1))) G32(m.iwram + (a & 0x7FFC)) = v;
    else wr32(a, v);
}
void st16(Cpu *c, u32 a, u32 v) {
    COST(S16);
    if (a >> 24 == 3 && !code_iw[(a & 0x7FFE) >> 1]) G16(m.iwram + (a & 0x7FFE)) = v;
    else if (a >> 24 == 2 && !code_ew[(a & 0x3FFFE) >> 1]) G16(m.ewram + (a & 0x3FFFE)) = v;
    else wr16(a, v);
}
void st8(Cpu *c, u32 a, u32 v) { COST(S16); wr8(a, v); }

u8 *ram_at(u32 a, u32 n) {
    u32 o = a & 0xFFFFFF;
    if (a >> 24 == 2 && o + n <= sizeof m.ewram) return m.ewram + o;
    if (a >> 24 == 3 && o + n <= sizeof m.iwram) return m.iwram + o;
    return 0;
}
int rom_load(const char *path) {
    FILE *f = res_open(path, "rb");
    if (!f) return 0;
    rom = calloc(1, 0x2000000);
    if (!rom) { fclose(f); return 0; }
    rom_size = fread(rom, 1, 0x2000000, f);
    fclose(f);
    for (u32 a = (rom_size + 1) & ~1u; a < 0x2000000; a += 2) G16(rom + a) = a >> 1;
    return rom_size >= 0xC0;
}

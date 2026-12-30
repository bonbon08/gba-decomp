/* Spielstandspeicher (SRAM, Flash, EEPROM) und Echtzeituhr */
#define _GNU_SOURCE
#include <stdlib.h>
#include <time.h>
#include "gba.h"
#include "platform.h"
static char file[1200];
static u16 gpio_rom[3];
static int has_rtc, mine = 1;
static u64 id;                  /* einmal beim Laden berechnet: die Uhr veraendert spaeter Bytes im Modulbereich */
int fixed_clock;                /* Messlaeufe: immer dieselbe Startzeit */

static int find(const char *tag) { return memmem(rom, rom_size, tag, strlen(tag)) != 0; }
void save_detect(void) {
    m.save_type = find("FLASH1M_V") ? SAVE_FLASH128 : find("FLASH_V") || find("FLASH512_V") ? SAVE_FLASH64 : find("EEPROM_V") ? SAVE_EEPROM
        : find("SRAM_V") || find("SRAM_F_V") ? SAVE_SRAM : SAVE_NONE;
    id = fnv(rom, rom_size < 0x100000 ? rom_size : 0x100000, FNV ^ rom_size);
    has_rtc = find("SIIRTC_V");
    memset(m.save, 0xFF, sizeof m.save);
    memcpy(gpio_rom, rom + 0xC4, 6);
    m.clock_base = 0;
    clock_now();
}
/* Ortszeit, damit im Netzwerkspiel alle dieselbe Uhr sehen */
static i64 zone(time_t t) {             /* Ortszeit minus Weltzeit; tm_gmtoff gibt es nicht ueberall */
    struct tm g = *gmtime(&t);
    g.tm_isdst = localtime(&t)->tm_isdst;
    return t - mktime(&g);
}
void clock_now(void) {
    time_t t = time(0);
    m.clock_base = fixed_clock ? 1767265200 : t + zone(t) - (i64)(m.frame * (u64)FRAME_CYCLES / CLOCK);
}
u64 rom_id(void) { return id; }
static u32 save_size(void) { return m.save_type == SAVE_FLASH128 ? 0x20000 : m.save_type == SAVE_FLASH64 ? 0x10000 : m.save_type == SAVE_SRAM ? 0x8000 : m.save_type == SAVE_EEPROM ? m.ee_bits == 6 ? 512 : 8192 : 0; }
void save_open(const char *path) {
    snprintf(file, sizeof file, "%s", path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(m.save, 1, sizeof m.save, f);
    fclose(f);
    if (m.save_type == SAVE_EEPROM && n) m.ee_bits = n <= 512 ? 6 : 14;
}
void save_flush(void) {
    if (!mine || !m.save_dirty || !file[0] || !save_size()) return;
    char tmp[1210];
    snprintf(tmp, sizeof tmp, "%s.neu", file);
    FILE *f = fopen(tmp, "wb");
    if (!f) { perror(tmp); return; }
    int ok = fwrite(m.save, 1, save_size(), f) == save_size();
    if (fclose(f) || !ok || file_replace(tmp, file)) perror(file); else m.save_dirty = 0;
}
void save_mine(int on) {
    char p[1200];
    if (!on) { save_flush(); mine = 0; return; }
    if (mine) return;
    mine = 1;
    memset(m.save, 0xFF, sizeof m.save);
    m.save_dirty = 0;
    snprintf(p, sizeof p, "%s", file);
    if (*p) save_open(p);
}
void save_keep_old(void) {
    char p[1210];
    save_flush();
    FILE *f = file[0] ? fopen(file, "rb") : 0;
    if (!f) return;
    fclose(f);
    snprintf(p, sizeof p, "%s.vorher", file);
    f = fopen(p, "wb");
    if (!f) { perror(p); return; }
    if (fwrite(m.save, 1, save_size(), f) != save_size()) perror(p);
    fclose(f);
}
u32 save_read(u32 a) {
    a &= 0xFFFF;
    if (m.save_type == SAVE_SRAM) return m.save[a & 0x7FFF];
    if (m.save_type == SAVE_FLASH64 || m.save_type == SAVE_FLASH128) {
        if (m.flash_id && a < 2) return (m.save_type == SAVE_FLASH128 ? 0x09C2 : 0x1B32) >> 8 * a & 255;
        return m.save[m.flash_bank << 16 | a];
    }
    return 0xFF;
}
void save_write(u32 a, u32 v) {
    a &= 0xFFFF;
    if (m.save_type == SAVE_SRAM) { m.save[a & 0x7FFF] = v; m.save_dirty = 1; return; }
    if (m.save_type != SAVE_FLASH64 && m.save_type != SAVE_FLASH128) return;
    /* 0 bereit, 1 AA gesehen, 2 Befehl erwartet, 3 loeschen: warten, 4 AA, 5 Loeschbefehl, 6 Byte schreiben, 7 Bank */
    switch (m.flash_state) {
    case 6: m.save[m.flash_bank << 16 | a] &= v; m.save_dirty = 1; m.flash_state = 0; return;
    case 7: if (!a) m.flash_bank = v & 1; m.flash_state = 0; return;
    case 0: case 3: if (a == 0x5555 && v == 0xAA) m.flash_state++; else if (v == 0xF0) { m.flash_id = 0; m.flash_state = 0; } return;
    case 1: case 4: m.flash_state = a == 0x2AAA && v == 0x55 ? m.flash_state + 1 : 0; return;
    case 2:
        m.flash_state = 0;
        if (a != 0x5555) return;
        if (v == 0x90) m.flash_id = 1;
        else if (v == 0xF0) m.flash_id = 0;
        else if (v == 0x80) m.flash_state = 3;
        else if (v == 0xA0) m.flash_state = 6;
        else if (v == 0xB0 && m.save_type == SAVE_FLASH128) m.flash_state = 7;
        return;
    case 5:
        if (v == 0x30) memset(m.save + (m.flash_bank << 16 | (a & 0xF000)), 0xFF, 0x1000);
        else if (v == 0x10 && a == 0x5555) memset(m.save, 0xFF, sizeof m.save);
        m.save_dirty = 1; m.flash_state = 0;
    }
}

/* --- EEPROM: serielle Bits ueber DMA 3 --- */
void eeprom_length(u32 n) {
    if (!m.ee_bits) m.ee_bits = n == 9 || n == 73 ? 6 : n == 17 || n == 81 ? 14 : 0;
}
void eeprom_write(u32 v) {
    u32 bits = m.ee_bits ? m.ee_bits : 14;
    m.ee_in = m.ee_in << 1 | v;
    m.ee_n++;
    if (m.ee_n == 1 && !v) { m.ee_n = 0; return; }
    if (m.ee_n == 2) m.ee_mode = v;                             /* 1 lesen, 0 schreiben */
    if (m.ee_n == 2 + bits) m.ee_addr = (m.ee_in & (bits == 6 ? 0x3F : 0x3FF)) * 8;
    if (m.ee_mode && m.ee_n == 3 + bits) {
        m.ee_out = 0;
        for (int i = 0; i < 8; i++) m.ee_out = m.ee_out << 8 | m.save[m.ee_addr + i];
        m.ee_pos = 68; m.ee_n = 0;
    }
    if (!m.ee_mode && m.ee_n == 2 + bits + 64) { for (int i = 0; i < 8; i++) m.save[m.ee_addr + i] = m.ee_in >> (56 - 8 * i); m.save_dirty = 1; }
    if (!m.ee_mode && m.ee_n == 2 + bits + 65) m.ee_n = 0;
}
u32 eeprom_read(void) {
    if (!m.ee_pos) return 1;
    m.ee_pos--;
    return m.ee_pos >= 64 ? 0 : m.ee_out >> m.ee_pos & 1;
}

/* --- Echtzeituhr S-3511 an den Modulanschluessen --- */
static u8 bcd(int v) { return v / 10 << 4 | v % 10; }
static void rtc_command(void) {
    m.rtc_cmd = m.rtc_buf[0];
    m.rtc_pos = 0;
    m.rtc_len = 0;
    if ((m.rtc_cmd & 0xF0) != 0x60) return;
    static const u8 length[8] = {0, 1, 7, 3, 0, 0, 0, 0};
    u32 what = m.rtc_cmd >> 1 & 7;
    m.rtc_len = length[what] * 8;
    if (!what) m.rtc_ctl = 0;
    if (!(m.rtc_cmd & 1)) return;
    time_t t = m.clock_base + m.frame * (u64)FRAME_CYCLES / CLOCK;
    struct tm *l = gmtime(&t);
    u8 now[7] = {bcd(l->tm_year % 100), bcd(l->tm_mon + 1), bcd(l->tm_mday), l->tm_wday, bcd(l->tm_hour), bcd(l->tm_min), bcd(l->tm_sec)};
    if (what == 1) m.rtc_buf[0] = 0x40 | m.rtc_ctl;
    else if (what == 2) memcpy(m.rtc_buf, now, 7);
    else memcpy(m.rtc_buf, now + 4, 3);
}
static void rtc_pins(u32 pins) {
    u32 sck = pins & 1, sio = pins >> 1 & 1, cs = pins >> 2 & 1;
    if (!cs) { m.rtc_n = 0; m.rtc_cmd = 0; m.rtc_len = 0; m.rtc_on = 0; }
    else if (!m.rtc_cs) { m.rtc_n = 0; m.rtc_on = 1; }
    else if (sck && !m.rtc_sck && m.rtc_on) {
        if (m.rtc_n < 8) { m.rtc_buf[0] = m.rtc_buf[0] << 1 | sio; if (++m.rtc_n == 8) rtc_command(); }
        else if (m.rtc_cmd & 1) { if (m.rtc_pos < m.rtc_len) { m.rtc_out = m.rtc_buf[m.rtc_pos >> 3] >> (m.rtc_pos & 7) & 1; m.rtc_pos++; } }
        else if (m.rtc_pos < m.rtc_len) {
            u8 *b = &m.rtc_buf[m.rtc_pos >> 3];
            *b = *b >> 1 | sio << 7;
            if (++m.rtc_pos == m.rtc_len && (m.rtc_cmd >> 1 & 7) == 1) m.rtc_ctl = m.rtc_buf[0] & 0x6A;
        }
    }
    m.rtc_cs = cs; m.rtc_sck = sck;
}
void gpio_show(void) {
    u16 *p = (u16 *)(rom + 0xC4);
    if (!has_rtc || !(m.gpio[2] & 1)) { memcpy(p, gpio_rom, 6); return; }
    p[0] = (m.gpio[0] & m.gpio[1]) | (~m.gpio[1] & 7 & m.rtc_out << 1);
    p[1] = m.gpio[1]; p[2] = 1;
}
void gpio_write(u32 a, u32 v) {
    if (!has_rtc) return;
    m.gpio[(a - 0x080000C4) >> 1] = v & 15;
    if (a == 0x080000C4) rtc_pins(m.gpio[0] & m.gpio[1]);
    gpio_show();
}

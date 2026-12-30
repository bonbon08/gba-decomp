/* Klang: vier Tongeneratoren und zwei Kanaele mit Abtastwerten, 32768 Hz Stereo */
#include "gba.h"
#define IO(a) m.io[(a) >> 1]
#define STEP (CLOCK / RATE)
#define RING 8192
int audio_on = 1, channel_mask = 63;
static i16 ring[RING][2];
static u32 ring_in, ring_out;

int audio_take(i16 *out, int max) {
    int n = 0;
    for (; n < max && ring_out != ring_in; n++, ring_out++) { *out++ = ring[ring_out % RING][0]; *out++ = ring[ring_out % RING][1]; }
    return n;
}
void audio_undo(u32 *mark) { if (*mark == ~0u) *mark = ring_in; else ring_in = *mark; }
void apu_reset(void) {
    memset(m.psg, 0, sizeof m.psg); memset(m.fifo, 0, sizeof m.fifo); memset(m.wave_ram, 0, sizeof m.wave_ram);
    m.snd_t = 0; m.snd_seq = 0;
    IO(0x88) = 0x200;
}
static const u16 env_reg[4] = {0x62, 0x68, 0x72, 0x78}, ctl_reg[4] = {0x64, 0x6C, 0x74, 0x7C};
static int dac(int n) { return n == 2 ? IO(0x70) >> 7 & 1 : IO(env_reg[n]) >> 11 != 0; }
static u32 sweep_next(void) {
    Psg *p = &m.psg[0];
    u32 d = p->sweep_f >> (IO(0x60) & 7);
    if (IO(0x60) & 8) { p->neg = 1; return p->sweep_f - d; }
    if (p->sweep_f + d > 2047) p->on = 0;
    return p->sweep_f + d;
}
static void trigger(int n) {
    Psg *p = &m.psg[n];
    p->on = dac(n);
    if (!p->len) p->len = n == 2 ? 256 : 64;
    p->vol = IO(env_reg[n]) >> 12;
    p->env_t = IO(env_reg[n]) >> 8 & 7;
    p->phase = 0;
    if (n == 2) p->wave_pos = 0;
    if (n == 3) p->lfsr = 0x7FFF;
    if (!n) {
        u32 t = IO(0x60) >> 4 & 7;
        p->sweep_f = IO(0x64) & 2047; p->sweep_t = t ? t : 8; p->sweep_on = t || IO(0x60) & 7; p->neg = 0;
        if (IO(0x60) & 7) sweep_next();
    }
}
static void sequence(void) {                    /* 512 Hz */
    u32 s = m.snd_seq++ & 7;
    if (!(s & 1)) for (int n = 0; n < 4; n++) if (IO(ctl_reg[n]) & 0x4000 && m.psg[n].len && !--m.psg[n].len) m.psg[n].on = 0;
    if ((s & 3) == 2) {
        Psg *p = &m.psg[0];
        if (p->sweep_on && !--p->sweep_t) {
            u32 t = IO(0x60) >> 4 & 7;
            p->sweep_t = t ? t : 8;
            if (t) {
                u32 f = sweep_next();
                if (p->on && IO(0x60) & 7) { p->sweep_f = f; IO(0x64) = (IO(0x64) & ~2047) | (f & 2047); sweep_next(); }
            }
        }
    }
    if (s == 7) for (int n = 0; n < 4; n++) {
        Psg *p = &m.psg[n];
        u32 e = IO(env_reg[n]);
        if (n == 2 || !(e >> 8 & 7) || !p->env_t || --p->env_t) continue;
        p->env_t = e >> 8 & 7;
        if (e >> 11 & 1) { if (p->vol < 15) p->vol++; } else if (p->vol) p->vol--;
    }
}
/* Mittelwert eines Generators ueber eine Abtastung, in Sechzehnteln: vermeidet Pfeifen bei hohen Toenen */
static i32 generate(int n) {
    static const u8 duty[4] = {0x01, 0x81, 0x87, 0x7E};
    Psg *p = &m.psg[n];
    if (!p->on) return 0;
    u32 f = IO(ctl_reg[n]) & 2047, period = n < 2 ? (2048 - f) * 16 : n == 2 ? (2048 - f) * 8 : 0;
    if (n == 3) { u32 r = IO(0x7C) & 7, s = IO(0x7C) >> 4 & 15; if (s > 13) return 0; period = (r ? r * 64 : 32) << s; }
    i32 sum = 0;
    for (u32 left = STEP; left;) {
        if (!p->phase) p->phase = period;
        u32 k = p->phase < left ? p->phase : left;
        i32 v;
        if (n < 2) v = duty[IO(env_reg[n]) >> 6 & 3] >> p->wave_pos & 1 ? (i32)p->vol : -(i32)p->vol;
        else if (n == 3) v = p->lfsr & 1 ? -(i32)p->vol : (i32)p->vol;
        else {
            u32 ctl = IO(0x70), bank = (ctl >> 6 & 1) ^ (ctl >> 5 & 1 & p->wave_pos >> 5), b = m.wave_ram[bank][p->wave_pos >> 1 & 15];
            v = (i32)(p->wave_pos & 1 ? b & 15 : b >> 4) * 2 - 15;
            static const u8 loud[4] = {0, 4, 2, 1};
            v = v * (IO(0x72) >> 15 ? 3 : loud[IO(0x72) >> 13 & 3]) / 4;
        }
        sum += v * (i32)k;
        p->phase -= k; left -= k;
        if (!p->phase) {
            if (n < 2) p->wave_pos = (p->wave_pos + 1) & 7;
            else if (n == 2) p->wave_pos = (p->wave_pos + 1) & 63;
            else { u32 x = (p->lfsr ^ p->lfsr >> 1) & 1; p->lfsr = p->lfsr >> 1 | x << 14; if (IO(0x7C) & 8) p->lfsr = (p->lfsr & ~64u) | x << 6; }
        }
    }
    return sum / (STEP / 16);
}
void apu_run(u64 to) {
    for (; m.snd_t + STEP <= to; m.snd_t += STEP) {
        if (m.snd_t / STEP % 64 == 0) sequence();
        i32 out[2] = {0, 0};
        if (IO(0x84) & 0x80) {
            u32 l = IO(0x80), h = IO(0x82);
            for (int n = 0; n < 4; n++) {
                i32 v = generate(n);
                if (!(channel_mask >> n & 1)) continue;
                if (l >> (12 + n) & 1) out[0] += v;
                if (l >> (8 + n) & 1) out[1] += v;
            }
            static const u8 ratio[4] = {1, 2, 4, 4};
            for (int s = 0; s < 2; s++) out[s] = out[s] * (i32)((l >> (s ? 0 : 4) & 7) + 1) * ratio[h & 3] / 4;
            for (int f = 0; f < 2; f++) {
                i32 v = m.fifo[f].now * (h >> (2 + f) & 1 ? 4 : 2) * 16;
                if (!(channel_mask >> (4 + f) & 1)) continue;
                if (h >> (9 + 4 * f) & 1) out[0] += v;
                if (h >> (8 + 4 * f) & 1) out[1] += v;
            }
        }
        if (!audio_on) continue;
        i16 *o = ring[ring_in++ % RING];
        for (int s = 0; s < 2; s++) { i32 v = out[s] * 3; o[s] = v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
        if (ring_in - ring_out > RING) ring_out = ring_in - RING;
    }
}
void fifo_push(int f, u32 v) {
    Fifo *q = &m.fifo[f];
    if (q->n > 28) { q->n = 0; q->at = 0; }
    for (int i = 0; i < 4; i++) q->q[(q->at + q->n++) & 31] = v >> 8 * i;
}
void fifo_timer(int timer) {
    if (!(IO(0x84) & 0x80)) return;
    for (int f = 0; f < 2; f++) {
        if ((IO(0x82) >> (10 + 4 * f) & 1) != timer) continue;
        Fifo *q = &m.fifo[f];
        if (q->n) { q->now = (i8)q->q[q->at]; q->at = (q->at + 1) & 31; q->n--; }
        if (q->n <= 16) dma_fifo(f);
    }
}
u32 apu_read(u32 a) {
    switch (a) {
    case 0x60: return IO(a) & 0x7F;
    case 0x62: case 0x68: return IO(a) & 0xFFC0;
    case 0x64: case 0x6C: case 0x74: return IO(a) & 0x4000;
    case 0x70: return IO(a) & 0xE0;
    case 0x72: return IO(a) & 0xE000;
    case 0x78: return IO(a) & 0xFF00;
    case 0x7C: return IO(a) & 0x40FF;
    case 0x80: return IO(a) & 0xFF77;
    case 0x82: return IO(a) & 0x770F;
    case 0x84: apu_run(NOW()); return (IO(a) & 0x80) | m.psg[0].on | m.psg[1].on << 1 | m.psg[2].on << 2 | m.psg[3].on << 3;
    case 0x88: return IO(a);
    }
    if (a >= 0x90 && a < 0xA0) { const u8 *w = m.wave_ram[!(IO(0x70) >> 6 & 1)] + (a & 14); return w[0] | w[1] << 8; }
    return 0;
}
/* Bit 16 in v: nur ein Byte wurde geschrieben */
void apu_write(u32 a, u32 v) {
    int byte = v >> 16 & 1, high = !byte || a & 1, low = !byte || !(a & 1);
    a &= ~1u;
    if (a >= 0xA0) {
        int f = a >= 0xA4;
        if (a > 0xA6) return;
        if (byte) { if (!high) fifo_push(f, (v & 255) * 0x01010101); return; }
        if (a & 2) fifo_push(f, m.fifo[f].half | (v & 0xFFFF) << 16); else m.fifo[f].half = v & 0xFFFF;
        return;
    }
    apu_run(NOW());
    if (a >= 0x90) {
        u8 *w = m.wave_ram[!(IO(0x70) >> 6 & 1)] + (a & 14);
        if (byte) w[high] = v; else { w[0] = v; w[1] = v >> 8; }
        return;
    }
    if (byte) v = high ? (IO(a) & 255) | (v & 255) << 8 : (IO(a) & 0xFF00) | (v & 255);
    if (!(IO(0x84) & 0x80) && a < 0x82) return;
    if (a == 0x84) {
        IO(a) = v & 0x80;
        if (!(v & 0x80)) { for (u32 r = 0x60; r < 0x82; r += 2) IO(r) = 0; memset(m.psg, 0, sizeof m.psg); m.fifo[0].now = m.fifo[1].now = 0; }
        return;
    }
    u32 was = IO(a);
    IO(a) = v;
    if (a == 0x82) {
        for (int f = 0; f < 2; f++) if (high && v >> (11 + 4 * f) & 1) { m.fifo[f].n = m.fifo[f].at = 0; m.fifo[f].now = 0; }
        IO(a) = v & 0x770F;
        return;
    }
    if (a == 0x60 && was & 8 && !(v & 8) && m.psg[0].neg) m.psg[0].on = 0;
    for (int n = 0; n < 4; n++) {
        if (a == env_reg[n]) { if (low) m.psg[n].len = n == 2 ? 256 - (v & 255) : 64 - (v & 63); if (high && !dac(n)) m.psg[n].on = 0; }
        if (a == ctl_reg[n] && high && v & 0x8000) trigger(n);
    }
    if (a == 0x70 && !(v & 0x80)) m.psg[2].on = 0;
}

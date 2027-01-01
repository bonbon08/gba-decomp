/* Register, Zeitgeber, DMA, Unterbrechungen und Bildablauf */
#include "cpu.h"
#include "link.h"
#define IO(a) m.io[(a) >> 1]
#define HDRAW 1006
#define LINE 1232
static const int tshift[4] = {0, 6, 8, 10};

static void irq_update(void) {
    m.irq_line = (IO(0x208) & 1) && IO(0x200) & IO(0x202) & 0x3FFF;
    if (IO(0x200) & IO(0x202) & 0x3FFF) m.halt = 0;
    if (m.irq_line && !m.cpu.i) force();
}
/* laesst den laufenden Code am naechsten Sprung zum Verteiler zurueckkehren */
void force(void) { m.deadline = NOW(); m.cpu.left = 0; }
void raise_irq(int bit) { IO(0x202) |= 1 << bit; irq_update(); }
static void reschedule(void) {
    u64 now = NOW(), next = m.ev[0];
    for (int i = 1; i < EV_N; i++) if (m.ev[i] < next) next = m.ev[i];
    m.deadline = next;
    m.cpu.left = (i64)(next - now);
    if (m.frame_done || (m.irq_line && !m.cpu.i)) force();
}

/* --- Zeitgeber --- */
static u32 timer_value(int n) {
    Timer *t = &m.tm[n];
    if (!(t->ctl & 0x80) || (n && t->ctl & 4)) return t->count;
    u64 d = (NOW() - t->t0) >> tshift[t->ctl & 3], left = 0x10000 - t->count;
    return d < left ? t->count + d : t->reload + (d - left) % (0x10000 - t->reload);
}
static void timer_plan(int n) {
    Timer *t = &m.tm[n];
    m.ev[EV_T0 + n] = t->ctl & 0x80 && !(n && t->ctl & 4) ? t->t0 + ((u64)(0x10000 - t->count) << tshift[t->ctl & 3]) : ~0ull;
}
static void timer_over(int n, u64 at) {
    Timer *t = &m.tm[n];
    t->count = t->reload; t->t0 = at;
    timer_plan(n);
    if (n < 2) { apu_run(at); fifo_timer(n); }
    if (t->ctl & 0x40) raise_irq(3 + n);
    if (n < 3 && (m.tm[n + 1].ctl & 0x84) == 0x84 && ++m.tm[n + 1].count > 0xFFFF) timer_over(n + 1, at);
}
static void timer_ctl(int n, u32 v) {
    Timer *t = &m.tm[n];
    u32 was = t->ctl;
    t->count = timer_value(n);
    t->t0 = NOW();
    t->ctl = v & 0xC7;
    if (!(was & 0x80) && v & 0x80) t->count = t->reload;
    timer_plan(n);
    reschedule();
}

/* --- DMA --- */
static void dma_run(int n) {
    Dma *d = &m.dma[n];
    u32 ctl = d->ctl, fifo = (n == 1 || n == 2) && (ctl >> 12 & 3) == 3, wide = ctl >> 10 & 1 || fifo;
    u32 step = wide ? 4 : 2, count = fifo ? 4 : d->n;
    static const i32 way[4] = {1, -1, 0, 1};
    i32 ds = fifo ? 0 : way[ctl >> 5 & 3] * (i32)step, ss = way[ctl >> 7 & 3] * (i32)step;
    if (d->src >> 24 >= 8 && d->src >> 24 < 14) ss = step;      /* das Modul zaehlt immer hoch */
    if (d->dst >> 24 == 13) eeprom_length(count);
    u32 s = d->src & ~(step - 1), t = d->dst & ~(step - 1);
    if (count) m.cpu.left -= 2 + 2 * (count - 1) * (wide ? 1 : 1);
    if (wide) for (u32 i = 0; i < count; i++, s += ss, t += ds) wr32(t, rd32(s));
    else for (u32 i = 0; i < count; i++, s += ss, t += ds) wr16(t, rd16(s));
    m.cpu.left -= (i32)count * ((d->src >> 24 >= 8 ? wide ? 3 : 1 : 0) + (t >> 24 == 2 || s >> 24 == 2 ? wide ? 5 : 2 : 0));
    d->src = s; d->dst = t;
    if (ctl & 0x4000) raise_irq(8 + n);
    if (ctl & 0x200 && ctl >> 12 & 3) {
        if (!fifo) { d->n = IO(0xB8 + 12 * n) & (n == 3 ? 0xFFFF : 0x3FFF); if (!d->n) d->n = n == 3 ? 0x10000 : 0x4000; }
        if ((ctl >> 5 & 3) == 3) d->dst = IO(0xB4 + 12 * n) | (u32)IO(0xB6 + 12 * n) << 16;
    } else { d->ctl &= ~0x8000u; IO(0xBA + 12 * n) &= 0x7FFF; }
}
static void dma_when(int timing) { for (int i = 0; i < 4; i++) if (m.dma[i].ctl & 0x8000 && (m.dma[i].ctl >> 12 & 3) == (u32)timing) dma_run(i); }
void dma_fifo(int which) {
    for (int i = 1; i < 3; i++) if ((m.dma[i].ctl & 0xB000) == 0xB000 && (m.dma[i].dst & 0xFFFFFFC) == 0x040000A0u + 4 * which) dma_run(i);
}
static void dma_ctl(int n, u32 v) {
    Dma *d = &m.dma[n];
    u32 was = d->ctl;
    d->ctl = v;
    if (was & 0x8000 || !(v & 0x8000)) return;
    int b = 0xB0 + 12 * n;
    d->src = (IO(b) | (u32)IO(b + 2) << 16) & (n ? 0x0FFFFFFF : 0x07FFFFFF);
    d->dst = (IO(b + 4) | (u32)IO(b + 6) << 16) & (n == 3 ? 0x0FFFFFFF : 0x07FFFFFF);
    d->n = IO(b + 8) & (n == 3 ? 0xFFFF : 0x3FFF);
    if (!d->n) d->n = n == 3 ? 0x10000 : 0x4000;
    if (!(v >> 12 & 3)) dma_run(n);
}

/* --- Bildablauf: je Zeile zwei Ereignisse --- */
static void line_event(void) {
    u32 y = IO(6);
    if (!m.hblank) {
        m.hblank = 1;
        m.ev[EV_LINE] += LINE - HDRAW;
        if (y < 160) ppu_line(y);
        if (IO(4) & 0x10) raise_irq(1);
        if (y < 160) dma_when(2);
        if (y >= 2 && y < 162 && (m.dma[3].ctl & 0xB000) == 0xB000) {       /* Bildaufnahme */
            dma_run(3);
            if (y == 161) { m.dma[3].ctl &= ~0x8000u; IO(0xDE) &= 0x7FFF; }
        }
        return;
    }
    m.hblank = 0;
    m.ev[EV_LINE] += HDRAW;
    y = y == 227 ? 0 : y + 1;
    IO(6) = y;
    if (y == (u32)IO(4) >> 8 && IO(4) & 0x20) raise_irq(2);
    if (y == 160) {
        ppu_frame();
        apu_run(m.ev[EV_LINE] - HDRAW);
        m.frame++;
        m.frame_done = 1;
        if (IO(4) & 8) raise_irq(0);
        dma_when(1);
    }
}
static void sio_event(void) {
    if (link_state == LINK_ON) { link_event(); return; }
    m.ev[EV_SIO] = ~0ull;
    IO(0x128) &= ~0x80;
    if (IO(0x128) & 0x4000) raise_irq(7);
}
void events(void) {
    for (;;) {
        int k = 0;
        for (int i = 1; i < EV_N; i++) if (m.ev[i] < m.ev[k]) k = i;
        if (m.ev[k] > NOW()) break;
        if (k == EV_LINE) line_event();
        else if (k == EV_SIO) sio_event();
        else timer_over(k - EV_T0, m.ev[k]);
    }
    reschedule();
}

/* --- Register --- */
u32 io_read(u32 a) {
    a &= 0xFFFFFE;
    if (a != 0x04 && a != 0x06 && a != 0x130 && a != 0x202) time_read = 1;
    if (a >= 0x400) return 0;
    if (a >= 0x60 && a < 0xA8) return apu_read(a);
    if (a >= 0x100 && a < 0x110) return a & 2 ? m.tm[a >> 2 & 3].ctl : timer_value(a >> 2 & 3);
    switch (a) {
    case 0x04: return (IO(4) & 0xFF38) | (IO(6) >= 160 && IO(6) < 227) | m.hblank << 1 | (IO(6) == IO(4) >> 8) << 2;
    case 0xBA: case 0xC6: case 0xD2: case 0xDE:
    case 0x00: case 0x02: case 0x06: case 0x08: case 0x0A: case 0x0C: case 0x0E: case 0x48: case 0x4A: case 0x50: case 0x52:
    case 0x120: case 0x122: case 0x124: case 0x126: case 0x12A: case 0x132: case 0x134: case 0x140: case 0x150: case 0x152: case 0x154: case 0x156: case 0x158:
    case 0x200: case 0x202: case 0x204: case 0x208: case 0x300: return IO(a);
    case 0x128: if (link_state == LINK_ON) return link_status(IO(a));
        return (IO(0x134) & 0xC000) == 0 && (IO(a) & 0x3000) == 0x2000 ? (IO(a) & ~0x78u) | 0x04 : IO(a);   /* Mehrspieler: niemand angeschlossen */
    case 0x130: return ~m.keys & 0x3FF;
    }
    return 0;
}
void keys_update(void) {
    u32 k = IO(0x132);
    if (k & 0x4000) { u32 want = k & 0x3FF, on = m.keys & want; if (k & 0x8000 ? on == want : on != 0) raise_irq(12); }
}
void io_write(u32 a, u32 v) {
    a &= 0xFFFFFE;
    if (a >= 0x400) return;
    if (a >= 0x60 && a < 0xA8) { apu_write(a, v); return; }
    switch (a) {
    case 0x04: IO(a) = v & 0xFF38; return;
    case 0x06: case 0x130: return;
    case 0x08: case 0x0A: IO(a) = v & 0xDFFF; return;
    case 0x28: case 0x2A: case 0x2C: case 0x2E: case 0x38: case 0x3A: case 0x3C: case 0x3E: {
        IO(a) = v;
        u32 b = a & ~3u;
        m.ref[a >= 0x38][(a & 4) != 0] = (i32)((IO(b) | (u32)IO(b + 2) << 16) << 4) >> 4;
        return;
    }
    case 0x48: case 0x4A: IO(a) = v & 0x3F3F; return;
    case 0x50: IO(a) = v & 0x3FFF; return;
    case 0x52: IO(a) = v & 0x1F1F; return;
    case 0xBA: case 0xC6: case 0xD2: case 0xDE: IO(a) = v & (a == 0xDE ? 0xFFE0 : 0xF7E0); dma_ctl((a - 0xBA) / 12, IO(a)); return;
    case 0x100: case 0x104: case 0x108: case 0x10C: m.tm[a >> 2 & 3].reload = v; return;
    case 0x102: case 0x106: case 0x10A: case 0x10E: timer_ctl(a >> 2 & 3, v); return;
    case 0x128:
        if (link_state == LINK_ON) { link_control(v); return; }
        IO(a) = v;
        if (v & 0x80) {                                         /* Uebertragung ohne Gegenstelle endet mit lauter Einsen */
            int multi = (v & 0x3000) == 0x2000, wide = v >> 12 & 1;
            if (!multi && !(v & 1)) return;                     /* fremder Takt: kommt nie */
            if (IO(0x134) & 0x8000) return;
            IO(0x120) = IO(0x122) = 0xFFFF;
            if (multi) IO(0x124) = IO(0x126) = 0xFFFF; else if (!wide) IO(0x12A) = 0xFF;
            m.ev[EV_SIO] = NOW() + (multi ? 8000 : wide ? 32 : 8) * (v & 2 ? 8 : 64);
            reschedule();
        }
        return;
    case 0x200: IO(a) = v & 0x3FFF; irq_update(); return;
    case 0x202: IO(a) &= ~v; irq_update(); return;
    case 0x204: IO(a) = v & 0x5FFF; costs_update(); code_region(&m.cpu); return;
    case 0x208: IO(a) = v & 1; irq_update(); return;
    case 0x300: IO(a) = v & 1; if (v >> 8) { m.halt = 1; force(); } return;
    }
    IO(a) = v;
}
void io_reset(void) {
    memset(m.io, 0, sizeof m.io);
    IO(0) = 0x80; IO(0x20) = IO(0x26) = IO(0x30) = IO(0x36) = 0x100; IO(0x134) = 0x8000; IO(0x300) = 1;
    IO(6) = 126;
    for (int i = 0; i < EV_N; i++) m.ev[i] = ~0ull;
    m.ev[EV_LINE] = NOW() + HDRAW;
    m.hblank = 0;
    memset(m.tm, 0, sizeof m.tm); memset(m.dma, 0, sizeof m.dma);
    costs_update();
    link_rebase();
}

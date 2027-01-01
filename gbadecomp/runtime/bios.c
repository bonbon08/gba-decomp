/* Nachbau der BIOS-Aufrufe; ein BIOS-Abbild wird nicht gebraucht */
#include <math.h>
#include "cpu.h"
#define IRQ_BACK 0x138          /* hierher kehrt der Unterbrechungscode des Spiels zurueck */
#define WAIT_LOOP 0x1A0
#define BUSY_LOOP 0x1B0         /* das Ergebnis steht schon da, die Rechenzeit laeuft noch und laesst sich unterbrechen */
#define FLAGS 0x03007FF8

static void clear(u32 a, u32 n) { for (; n; n -= 4, a += 4) wr32(a, 0); }
static void stacks(Cpu *c) {
    memset(c->r, 0, sizeof c->r); memset(c->bank, 0, sizeof c->bank); memset(c->high, 0, sizeof c->high);
    c->mode = 31; c->t = c->i = c->f = 0; c->spsr = 0;
    c->bank[2][0] = 0x03007FA0; c->bank[3][0] = 0x03007FE0; c->r[13] = 0x03007F00;
    c->nf = c->cf = c->vf = 0; c->zf = 1;
}
void machine_reset(void) {
    memset(&m.cpu, 0, sizeof m.cpu);
    m.deadline = 0;
    memset(m.iwram, 0, sizeof m.iwram); memset(m.ewram, 0, sizeof m.ewram);
    memset(m.vram, 0, sizeof m.vram); memset(m.pal, 0, sizeof m.pal); memset(m.oam, 0, sizeof m.oam);
    m.halt = m.crashed = m.irq_line = m.frame_done = 0;
    m.frame = 0;
    m.bios_word = 0xE129F000;
    memset(m.gpio, 0, sizeof m.gpio);
    io_reset(); apu_reset();
    stacks(&m.cpu);
    m.cpu.pc = 0x08000000;
}
static void ram_reset(u32 f) {
    if (f & 1) clear(0x02000000, 0x40000);
    if (f & 2) clear(0x03000000, 0x7E00);
    if (f & 4) clear(0x05000000, 0x400);
    if (f & 8) clear(0x06000000, 0x18000);
    if (f & 16) clear(0x07000000, 0x400);
    if (f & 32) { for (u32 a = 0x04000120; a < 0x04000130; a += 2) io_write(a, 0); io_write(0x04000134, 0x8000); io_write(0x04000140, 0); }
    if (f & 64) { for (u32 a = 0x04000060; a < 0x04000090; a += 2) if (a != 0x04000088) io_write(a, 0); io_write(0x04000088, 0x200); }
    if (f & 128) {
        for (u32 a = 0x04000004; a < 0x04000060; a += 2) io_write(a, 0);
        for (u32 a = 0x040000B0; a < 0x04000110; a += 2) io_write(a, 0);
        for (u32 a = 0x04000020; a <= 0x04000030; a += 16) { io_write(a, 0x100); io_write(a + 6, 0x100); }
        io_write(0x04000200, 0); io_write(0x04000202, 0xFFFF); io_write(0x04000204, 0); io_write(0x04000208, 0);
    }
    io_write(0x04000000, 0x80);
}
static void divide(Cpu *c, i32 a, i32 b) {
    if (!b) { c->r[0] = a < 0 ? -1 : 1; c->r[1] = a; c->r[3] = 1; return; }
    i64 q = (i64)a / b;
    c->r[0] = (u32)q; c->r[1] = (u32)((i64)a % b); c->r[3] = (u32)(q < 0 ? -q : q);
}
static i32 arctan(Cpu *c, i32 x) {
    static const i32 k[7] = {0x390, 0x91C, 0xFB6, 0x16AA, 0x2081, 0x3651, 0xA2F9};
    i32 a = -((x * x) >> 14), b = 0xA9;
    for (int i = 0; i < 7; i++) b = ((b * a) >> 14) + k[i];
    if (c) { c->r[1] = a; c->r[3] = b; }
    return (x * b) >> 16;
}
static u32 arctan2(i32 x, i32 y) {
    if (!y) return x >= 0 ? 0 : 0x8000;
    if (!x) return y >= 0 ? 0x4000 : 0xC000;
    if (y >= 0) {
        if (x >= 0) { if (x >= y) return arctan(0, (y << 14) / x); }
        else if (-x >= y) return arctan(0, (y << 14) / x) + 0x8000;
        return 0x4000 - arctan(0, (x << 14) / y);
    }
    if (x <= 0) { if (-x > -y) return arctan(0, (y << 14) / x) + 0x8000; }
    else if (x >= -y) return arctan(0, (y << 14) / x) + 0x10000;
    return 0xC000 - arctan(0, (x << 14) / y);
}
static u32 root(u32 x) { u32 r = 0; for (u32 b = 1u << 15; b; b >>= 1) if ((u64)(r | b) * (r | b) <= x) r |= b; return r; }
static i32 sine(u32 a) { return (i32)lrint(sin((a & 255) * 3.14159265358979323846 / 128) * 16384); }

/* Zielseite der Entpacker: byteweise oder, fuer den Bildspeicher, in Halbworten */
typedef struct { u32 at, buf, half; } Out;
static void put(Out *o, u32 v) {
    if (!o->half) { wr8(o->at++, v); return; }
    if (o->at & 1) wr16(o->at - 1, o->buf | v << 8); else o->buf = v;
    o->at++;
}
static void unlz(Cpu *c, int half) {
    u32 s = c->r[0], n = rd32(s) >> 8, start = c->r[1];
    Out o = {start, 0, half};
    s += 4;
    while (o.at - start < n) {
        u32 f = rd8(s++);
        for (int i = 0; i < 8 && o.at - start < n; i++, f <<= 1) {
            if (f & 128) {
                u32 x = rd8(s) << 8 | rd8(s + 1), len = (x >> 12) + 3, d = (x & 0xFFF) + 1;
                s += 2;
                while (len-- && o.at - start < n) {
                    u32 from = o.at - d;
                    put(&o, half && (from | 1) == (o.at | 1) && !(from & 1) ? o.buf : rd8(from));
                }
            } else put(&o, rd8(s++));
        }
    }
    if (half && o.at & 1) wr16(o.at - 1, o.buf);
    c->r[0] = s; c->r[1] = o.at; c->r[3] = 0;
    c->left -= n * 14;
}
static void unrle(Cpu *c, int half) {
    u32 s = c->r[0], n = rd32(s) >> 8, start = c->r[1];
    Out o = {start, 0, half};
    s += 4;
    while (o.at - start < n) {
        u32 f = rd8(s++), len = (f & 127) + (f & 128 ? 3 : 1), v = f & 128 ? rd8(s++) : 0;
        while (len-- && o.at - start < n) put(&o, f & 128 ? v : rd8(s++));
    }
    while (o.at & 3 && half) put(&o, 0);
    c->r[0] = s; c->r[1] = o.at; c->r[3] = 0;
    c->left -= n * 10;
}
static void unhuff(Cpu *c) {
    u32 s = c->r[0] & ~3u, head = rd32(s), bits = head & 15, n = head >> 8, d = c->r[1], tree = s + 5, node = tree, buf = 0, have = 0;
    s += 4 + (rd8(s + 4) + 1) * 2;
    if (!bits || 32 % bits) return;
    for (u32 done = 0; done < n; s += 4) {
        u32 w = rd32(s);
        for (int i = 0; i < 32 && done < n; i++, w <<= 1) {
            u32 v = rd8(node), right = w >> 31, next = (node & ~1u) + ((v & 63) + 1) * 2 + right;
            if (v & (right ? 64 : 128)) {
                buf |= (rd8(next) & ((1u << bits) - 1)) << have;
                have += bits;
                if (have == 32) { wr32(d, buf); d += 4; done += 4; buf = have = 0; }
                node = tree;
            } else node = next;
        }
        if (s >> 24 > 13) break;
    }
    c->r[0] = s; c->r[1] = d; c->r[3] = 0;
    c->left -= n * 40;
}
static void undiff(Cpu *c, int wide, int half) {
    u32 s = c->r[0], n = rd32(s) >> 8, v = 0;
    Out o = {c->r[1], 0, half};
    s += 4;
    for (u32 i = 0; i < n; i += wide ? 2 : 1) {
        if (wide) { v += rd16(s); wr16(o.at, v); o.at += 2; s += 2; } else { v = (v + rd8(s++)) & 255; put(&o, v); }
    }
    c->r[0] = s; c->r[1] = o.at;
    c->left -= n * 10;
}
static void unbits(Cpu *c) {
    u32 s = c->r[0], d = c->r[1], p = c->r[2], n = rd16(p), sw = rd8(p + 2), dw = rd8(p + 3), base = rd32(p + 4), buf = 0, have = 0;
    if (!sw || sw > 8 || !dw || dw > 32) return;
    for (u32 i = 0; i < n; i++) {
        u32 x = rd8(s++);
        for (u32 b = 0; b < 8; b += sw) {
            u32 v = x >> b & ((1u << sw) - 1);
            if (v || base >> 31) v += base & 0x7FFFFFFF;
            buf |= v << have;
            have += dw;
            if (have >= 32) { wr32(d, buf); d += 4; buf = have = 0; }
        }
    }
    c->left -= n * 60;
}
static void copy_set(Cpu *c, int fast) {
    u32 s = c->r[0], d = c->r[1], n = c->r[2] & 0x1FFFFF, fill = c->r[2] >> 24 & 1, wide = fast || c->r[2] >> 26 & 1;
    if (fast) n = (n + 7) & ~7u;
    c->left -= 40 + (i32)n * (fast ? 1 : 5);
    if (wide) {
        s &= ~3u; d &= ~3u;
        c->left -= (i32)n * ((fill ? 0 : access_cost(s, 1, 1)) + access_cost(d, 1, 1));
        u32 v = rd32(s);
        for (; n; n--, d += 4) { if (!fill) { v = rd32(s); s += 4; } wr32(d, v); }
    } else {
        s &= ~1u; d &= ~1u;
        c->left -= (i32)n * 4;
        u32 v = rd16(s);
        for (; n; n--, d += 2) { if (!fill) { v = rd16(s); s += 2; } wr16(d, v); }
    }
}
static void affine_bg(Cpu *c) {
    u32 s = c->r[0], d = c->r[1];
    for (u32 n = c->r[2]; n; n--, s += 20, d += 16) {
        i32 ox = rd32(s), oy = rd32(s + 4), cx = (i16)rd16(s + 8), cy = (i16)rd16(s + 10), sx = (i16)rd16(s + 12), sy = (i16)rd16(s + 14);
        u32 a = rd16(s + 16) >> 8;
        i32 co = sine(a + 64), si = sine(a), pa = (sx * co) >> 14, pb = -((sx * si) >> 14), pc = (sy * si) >> 14, pd = (sy * co) >> 14;
        wr16(d, pa); wr16(d + 2, pb); wr16(d + 4, pc); wr16(d + 6, pd);
        wr32(d + 8, ox - pa * cx - pb * cy); wr32(d + 12, oy - pc * cx - pd * cy);
        c->left -= 180;
    }
}
static void affine_obj(Cpu *c) {
    u32 s = c->r[0], d = c->r[1], step = c->r[3];
    for (u32 n = c->r[2]; n; n--, s += 8, d += 4 * step) {
        i32 sx = (i16)rd16(s), sy = (i16)rd16(s + 2);
        u32 a = rd16(s + 4) >> 8;
        i32 co = sine(a + 64), si = sine(a);
        wr16(d, (sx * co) >> 14); wr16(d + step, -((sx * si) >> 14)); wr16(d + 2 * step, (sy * si) >> 14); wr16(d + 3 * step, (sy * co) >> 14);
        c->left -= 120;
    }
}
static void work(Cpu *c, u32 n) {
    u32 *r = c->r;
    c->left -= 45;
    m.bios_word = 0xE3A02004;
    if (n >= 0x0B && n <= 0x18 && n != 0x0D && !(r[0] & 0x0E000000)) return;        /* wie das Original: nicht aus dem BIOS lesen */
    switch (n) {
    case 0x00: {
        u32 to = rd8(0x03007FFA) ? 0x02000000 : 0x08000000;
        clear(0x03007E00, 0x200);
        stacks(c); c->pc = to; force(); return;
    }
    case 0x01: ram_reset(r[0]); return;
    case 0x02: m.halt = 1; force(); return;
    case 0x03: m.halt = 1; force(); return;
    case 0x05: r[0] = r[1] = 1;                                 /* faellt durch */
    case 0x04:
        if (r[0]) wr16(FLAGS, rd16(FLAGS) & ~r[1]);
        m.wait = r[1];
        io_write(0x04000208, 1);
        {
            u32 i = c->i;
            exception(c, 19, c->pc, WAIT_LOOP);
            c->i = i;
        }
        return;
    case 0x06: divide(c, r[0], r[1]); c->left -= 80; return;
    case 0x07: divide(c, r[1], r[0]); c->left -= 83; return;
    case 0x08: r[0] = root(r[0]); c->left -= 150; return;
    case 0x09: r[0] = (u32)arctan(c, (i32)r[0]); c->left -= 40; return;
    case 0x0A: r[0] = arctan2((i32)r[0], (i32)r[1]) & 0xFFFF; r[3] = 0x170; c->left -= 120; return;
    case 0x0B: copy_set(c, 0); return;
    case 0x0C: copy_set(c, 1); return;
    case 0x0D: r[0] = 0xBAAE187F; r[1] = 1; r[3] = 0x4000; return;
    case 0x0E: affine_bg(c); return;
    case 0x0F: affine_obj(c); return;
    case 0x10: unbits(c); return;
    case 0x11: unlz(c, 0); return;
    case 0x12: unlz(c, 1); return;
    case 0x13: unhuff(c); return;
    case 0x14: unrle(c, 0); return;
    case 0x15: unrle(c, 1); return;
    case 0x16: undiff(c, 0, 0); return;
    case 0x17: undiff(c, 0, 1); return;
    case 0x18: undiff(c, 1, 1); return;
    case 0x19: io_write(0x04000088, r[0] ? 0x200 : 0); return;
    case 0x1F: r[0] = (u32)(rd32(r[0] + 4) / exp2((180.0 - r[1] - r[2] / 256.0) / 12)); return;
    case 0x25: r[0] = 1; return;                                /* MultiBoot: geht nicht */
    case 0x28: case 0x29: return;
    }
    static u32 told[8];
    if (n < 256 && !(told[n >> 5] >> (n & 31) & 1)) { told[n >> 5] |= 1u << (n & 31); fprintf(stderr, "BIOS-Aufruf %02x fehlt (bei %08x)\n", n, c->pc); }
}
/* Einstieg in den Unterbrechungscode des Spiels, wie ihn das BIOS vornimmt */
void irq_enter(Cpu *c) {
    exception(c, 18, c->pc + 4, 0);
    u32 *r = c->r;
    r[13] -= 24;
    for (int i = 0; i < 4; i++) wr32(r[13] + 4 * i, r[i]);
    wr32(r[13] + 16, r[12]); wr32(r[13] + 20, r[14]);
    r[0] = 0x04000000; r[14] = IRQ_BACK;
    c->pc = rd32(0x03007FFC) & ~3u;
    c->left -= 24;
}
void swi(Cpu *c, u32 n) {
    u64 before = NOW();                     /* nicht c->left: das setzt force() zurueck, wenn der Aufruf auf Code schreibt */
    u64 until = m.deadline;
    work(c, n);
    if (n < 0x0B || n > 0x18 || NOW() - before < 400) return;
    u32 rest = NOW() - before, i = c->i;
    /* Vielleicht wartet darunter schon ein anderer Aufruf, denn der Unterbrechungscode darf selbst das BIOS rufen: dessen Rueckweg aufheben */
    u32 lr = c->mode == 19 ? c->r[14] : c->bank[3][1], spsr = c->mode == 19 ? c->spsr : c->bank[3][2];
    c->left += rest;
    if (m.deadline != until) force();       /* das naechste Ereignis neu bestimmen, gerechnet von hier */
    exception(c, 19, c->pc, BUSY_LOOP);
    c->i = i;
    c->r[13] -= 12;
    wr32(c->r[13], rest); wr32(c->r[13] + 4, lr); wr32(c->r[13] + 8, spsr);
}
void bios_step(Cpu *c) {
    u32 *r = c->r;
    if (c->pc == BUSY_LOOP) {
        i32 rest = rd32(c->r[13]), now = c->left < 1 ? 1 : c->left;
        if (rest > now) { c->left -= now; wr32(c->r[13], rest - now); return; }
        c->left -= rest > 0 ? rest : 0;
        u32 to = c->r[14], back = c->spsr;
        c->r[14] = rd32(c->r[13] + 4); c->spsr = rd32(c->r[13] + 8);
        c->r[13] += 12;
        set_cpsr(c, back);
        c->pc = to & (c->t ? ~1u : ~3u);
        return;
    }
    if (c->pc == IRQ_BACK) {
        for (int i = 0; i < 4; i++) r[i] = rd32(r[13] + 4 * i);
        r[12] = rd32(r[13] + 16); r[14] = rd32(r[13] + 20);
        r[13] += 24;
        u32 to = r[14] - 4;
        set_cpsr(c, c->spsr);
        c->pc = to;
        c->left -= 16;
        m.bios_word = 0xE55EC002;
        return;
    }
    if (c->pc == WAIT_LOOP) {
        u32 f = rd16(FLAGS);
        if (f & m.wait) {
            wr16(FLAGS, f & ~m.wait);
            u32 to = r[14];
            set_cpsr(c, c->spsr);
            c->pc = to;
            c->left -= 20;
            m.bios_word = 0xE3A02004;
        } else { m.halt = 1; force(); }
        return;
    }
    if (c->pc == 0) { machine_reset(); return; }
    if (!m.crashed) fprintf(stderr, "Sprung ins BIOS nach %08x\n", c->pc);
    m.crashed = 1;
}

/* ARM7TDMI-Interpreter: fuehrt aus, was nicht uebersetzt ist, und dient als Pruefmassstab */
#include "cpu.h"

static int bank_of(u32 mode) { switch (mode & 31) { case 17: return 1; case 18: return 2; case 19: return 3; case 23: return 4; case 27: return 5; default: return 0; } }
void set_mode(Cpu *c, u32 mode) {
    int a = bank_of(c->mode), b = bank_of(mode);
    c->mode = mode & 31;
    if (a == b) return;
    c->bank[a][0] = c->r[13]; c->bank[a][1] = c->r[14]; c->bank[a][2] = c->spsr;
    c->r[13] = c->bank[b][0]; c->r[14] = c->bank[b][1]; c->spsr = c->bank[b][2];
    if ((a == 1) != (b == 1)) for (int i = 0; i < 5; i++) { c->high[a == 1][i] = c->r[8 + i]; c->r[8 + i] = c->high[b == 1][i]; }
}
u32 get_cpsr(Cpu *c) { return (c->nf & 0x80000000) | (u32)!c->zf << 30 | c->cf << 29 | c->vf << 28 | c->i << 7 | c->f << 6 | c->t << 5 | c->mode; }
static void set_flags(Cpu *c, u32 v) { c->nf = v; c->zf = !(v >> 30 & 1); c->cf = v >> 29 & 1; c->vf = v >> 28 & 1; }
void set_cpsr(Cpu *c, u32 v) {
    set_flags(c, v);
    set_mode(c, v);
    c->t = v >> 5 & 1; c->f = v >> 6 & 1;
    u32 was = c->i;
    c->i = v >> 7 & 1;
    if (was && !c->i && m.irq_line) force();
}
void exception(Cpu *c, u32 mode, u32 ret, u32 vector) {
    u32 p = get_cpsr(c);
    set_mode(c, mode);
    c->spsr = p; c->r[14] = ret; c->t = 0; c->i = 1;
    c->pc = vector;
}
void jump(Cpu *c, u32 to) { c->pc = to & (c->t ? ~1u : ~3u); c->left -= c->fj; c->jumped = 1; }
void jump_x(Cpu *c, u32 to) { c->t = to & 1; c->pc = to & (c->t ? ~1u : ~3u); c->left -= c->fj; c->jumped = 1; }

/* Blocktransfer: erster Zugriff voll, weitere fortlaufend */
void ldm(Cpu *c, u32 a, u32 list) {
    int seq = 0;
    a &= ~3u;
    for (u32 l = list; l; l &= l - 1, a += 4, seq = 1) { c->left -= access_cost(a, 1, seq); c->r[__builtin_ctz(l)] = rd32(a); }
    c->left--;
}
u32 ldm_pc(Cpu *c, u32 a, u32 list) {
    ldm(c, a, list & 0x7FFF);
    a = (a & ~3u) + 4 * __builtin_popcount(list & 0x7FFF);
    c->left -= access_cost(a, 1, 1);
    return rd32(a);
}
void stm(Cpu *c, u32 a, u32 list) {
    int seq = 0;
    a &= ~3u;
    for (u32 l = list; l; l &= l - 1, a += 4, seq = 1) { c->left -= access_cost(a, 1, seq); wr32(a, c->r[__builtin_ctz(l)]); }
}

static int cond(Cpu *c, u32 n) {
    switch (n) {
    case 0: return EQ; case 1: return NE; case 2: return CS; case 3: return CC; case 4: return MI; case 5: return PL; case 6: return VS; case 7: return VC;
    case 8: return HI; case 9: return LS; case 10: return GE; case 11: return LT; case 12: return GT; case 13: return LE; case 14: return 1; default: return 0;
    }
}
static void undefined(Cpu *c) {
    if (!m.crashed) fprintf(stderr, "Unbekannter Befehl bei %08x\n", c->pc);
    m.crashed = 1; c->jumped = 1; force();
}
#define R(n) ((n) == 15 ? c->pc + 8 : c->r[n])

static u32 alu(Cpu *c, u32 op, u32 s, u32 a, u32 b) {   /* C aus dem Schieber ist schon gesetzt */
    switch (op) {
    case 0: case 8: a &= b; return s ? nz(c, a) : a;
    case 1: case 9: a ^= b; return s ? nz(c, a) : a;
    case 2: case 10: return s ? subs(c, a, b) : a - b;
    case 3: return s ? subs(c, b, a) : b - a;
    case 4: case 11: return s ? adds(c, a, b) : a + b;
    case 5: return s ? adcs(c, a, b) : a + b + c->cf;
    case 6: return s ? sbcs(c, a, b) : a - b - !c->cf;
    case 7: return s ? sbcs(c, b, a) : b - a - !c->cf;
    case 12: a |= b; return s ? nz(c, a) : a;
    case 13: return s ? nz(c, b) : b;
    case 14: a &= ~b; return s ? nz(c, a) : a;
    default: return s ? nz(c, ~b) : ~b;
    }
}
static u32 shift_imm(Cpu *c, u32 x, u32 type, u32 n, int s) {
    switch (type) {
    case 0: if (!n) return x; return s ? lsls(c, x, n) : x << n;
    case 1: if (!n) n = 32; return s ? lsrs(c, x, n) : lsr(x, n);
    case 2: if (!n) n = 32; return s ? asrs(c, x, n) : asr(x, n);
    default: if (!n) return s ? rrxs(c, x) : rrx(c, x); return s ? rors(c, x, n) : ror(x, n);
    }
}
static void data_op(Cpu *c, u32 op) {
    u32 code = op >> 21 & 15, s = op >> 20 & 1, rd = op >> 12 & 15, rn = op >> 16 & 15, b, a, pc8 = c->pc + 8;
    u32 old_c = c->cf;
    if (op >> 25 & 1) {
        u32 rot = op >> 7 & 30;
        b = ror(op & 255, rot);
        if (s && rot) c->cf = b >> 31;
        a = R(rn);
    } else if (op >> 4 & 1) {                                   /* Registerschub: ein Takt mehr, pc ist weiter */
        u32 rm = op & 15, n = c->r[op >> 8 & 15], x = rm == 15 ? pc8 + 4 : c->r[rm];
        c->left--;
        switch (op >> 5 & 3) {
        case 0: b = s ? lsls(c, x, n) : lsl(x, n); break;
        case 1: b = s ? lsrs(c, x, n) : lsr(x, n); break;
        case 2: b = s ? asrs(c, x, n) : asr(x, n); break;
        default: b = s ? rors(c, x, n) : ror(x, n);
        }
        a = rn == 15 ? pc8 + 4 : c->r[rn];
    } else {
        b = shift_imm(c, R(op & 15), op >> 5 & 3, op >> 7 & 31, s);
        a = R(rn);
    }
    if (code >= 5 && code <= 7) { u32 t = c->cf; c->cf = old_c; (void)t; }     /* rechnet mit dem alten Uebertrag */
    if (rd == 15 && s) {
        u32 x = alu(c, code, 0, a, b), p = c->spsr;
        if (code >= 8 && code <= 11) { set_cpsr(c, p); return; }
        c->left -= c->fj;
        set_cpsr(c, p);
        c->pc = x & (c->t ? ~1u : ~3u); c->jumped = 1;
        return;
    }
    u32 x = alu(c, code, s, a, b);
    if (code >= 8 && code <= 11) return;
    if (rd == 15) jump(c, x); else c->r[rd] = x;
}
static void psr_op(Cpu *c, u32 op) {
    int saved = op >> 22 & 1;
    if (!(op >> 21 & 1)) { c->r[op >> 12 & 15] = saved ? c->spsr : get_cpsr(c); return; }
    u32 v = op >> 25 & 1 ? ror(op & 255, op >> 7 & 30) : c->r[op & 15], mask = 0;
    if (op >> 16 & 1) mask |= 0xFF;
    if (op >> 19 & 1) mask |= 0xF0000000;
    if (saved) { c->spsr = (c->spsr & ~mask) | (v & mask); return; }
    if ((c->mode & 31) == 16) mask &= 0xF0000000;
    mask &= ~0x20u;
    set_cpsr(c, (get_cpsr(c) & ~mask) | (v & mask));
}
static void block_op(Cpu *c, u32 op) {
    u32 rn = op >> 16 & 15, list = op & 0xFFFF, up = op >> 23 & 1, pre = op >> 24 & 1, load = op >> 20 & 1, back = op >> 21 & 1, s = op >> 22 & 1;
    u32 n = __builtin_popcount(list), base = c->r[rn], a, end;
    if (!list) { list = 0x8000; n = 16; }                       /* leere Liste: nur pc, Basis wandert um 64 */
    end = up ? base + 4 * n : base - 4 * n;
    a = up ? base + (pre ? 4 : 0) : end + (pre ? 0 : 4);
    u32 mode = c->mode;
    int user = s && !(load && list >> 15);
    if (user) set_mode(c, 31);
    if (load) {
        if (back) { if (user) { set_mode(c, mode); c->r[rn] = end; set_mode(c, 31); } else c->r[rn] = end; }
        if (list >> 15) {
            u32 to = ldm_pc(c, a, list);
            if (s) { c->left -= c->fj; set_cpsr(c, c->spsr); c->pc = to & (c->t ? ~1u : ~3u); c->jumped = 1; }
            else jump(c, to);
        } else ldm(c, a, list);
        if (user) set_mode(c, mode);
        return;
    }
    a &= ~3u;
    int seq = 0;
    for (int i = 0; i < 16; i++) if (list >> i & 1) {
        u32 v = i == 15 ? c->pc + 12 : c->r[i];
        c->left -= access_cost(a, 1, seq);
        wr32(a, v);
        if (!seq && back && !user) c->r[rn] = end;              /* erst nach dem ersten Wort */
        seq = 1; a += 4;
    }
    if (user) { set_mode(c, mode); if (back) c->r[rn] = end; }
}
void arm_exec(Cpu *c, u32 op) {
    if (op >> 28 != 14 && !cond(c, op >> 28)) return;
    switch (op >> 25 & 7) {
    case 0:
        if ((op & 0x0FFFFFF0) == 0x012FFF10) { jump_x(c, R(op & 15)); return; }
        if ((op & 0x90) == 0x90) {
            u32 kind = op >> 5 & 3, rd = op >> 12 & 15, rn = op >> 16 & 15;
            if (!kind) {
                u32 rs = c->r[op >> 8 & 15], rm = c->r[op & 15];
                if (op >> 24 & 1) {                             /* SWP */
                    u32 a = R(rn), v;
                    if (op >> 22 & 1) { v = ld8(c, a); st8(c, a, rm); } else { v = ld32(c, a); st32(c, a, rm); }
                    c->r[rd] = v;
                } else if (op >> 23 & 1) {
                    u64 x = op >> 22 & 1 ? (u64)((i64)(i32)rm * (i32)rs) : (u64)rm * rs;
                    if (op >> 21 & 1) { x += (u64)c->r[rn] << 32 | c->r[rd]; c->left--; }
                    c->r[rd] = x; c->r[rn] = x >> 32;
                    c->left -= 1 + (op >> 22 & 1 ? mul_time(rs) : umul_time(rs));
                    if (op >> 20 & 1) { c->nf = x >> 32; c->zf = x != 0; }
                } else {
                    u32 x = rm * rs;
                    if (op >> 21 & 1) { x += c->r[rd]; c->left--; }
                    c->left -= mul_time(rs);
                    c->r[rn] = op >> 20 & 1 ? nz(c, x) : x;
                }
                return;
            }
            u32 off = op >> 22 & 1 ? (op >> 4 & 0xF0) | (op & 15) : c->r[op & 15], base = R(rn);
            u32 to = op >> 23 & 1 ? base + off : base - off, pre = op >> 24 & 1, a = pre ? to : base, back = !pre || op >> 21 & 1;
            if (op >> 20 & 1) {
                u32 v = kind == 1 ? ld16(c, a) : kind == 2 ? lds8(c, a) : lds16(c, a);
                if (back) c->r[rn] = to;
                if (rd == 15) jump(c, v); else c->r[rd] = v;
            } else if (kind == 1) { u32 v = rd == 15 ? c->pc + 12 : c->r[rd]; st16(c, a, v); if (back) c->r[rn] = to; }
            else undefined(c);
            return;
        }
        if ((op & 0x01900000) == 0x01000000) { psr_op(c, op); return; }
        data_op(c, op); return;
    case 1:
        if ((op & 0x01900000) == 0x01000000) { psr_op(c, op); return; }
        data_op(c, op); return;
    case 3: if (op >> 4 & 1) { undefined(c); return; }          /* faellt durch */
    case 2: {
        u32 rd = op >> 12 & 15, rn = op >> 16 & 15, base = R(rn);
        u32 off = op >> 25 & 1 ? shift_imm(c, c->r[op & 15], op >> 5 & 3, op >> 7 & 31, 0) : op & 0xFFF;
        u32 to = op >> 23 & 1 ? base + off : base - off, pre = op >> 24 & 1, a = pre ? to : base, back = !pre || op >> 21 & 1;
        if (op >> 20 & 1) {
            u32 v = op >> 22 & 1 ? ld8(c, a) : ld32(c, a);
            if (back) c->r[rn] = to;
            if (rd == 15) jump(c, v); else c->r[rd] = v;
        } else {
            u32 v = rd == 15 ? c->pc + 12 : c->r[rd];
            if (op >> 22 & 1) st8(c, a, v); else st32(c, a, v);
            if (back) c->r[rn] = to;
        }
        return;
    }
    case 4: block_op(c, op); return;
    case 5:
        if (op >> 24 & 1) c->r[14] = c->pc + 4;
        jump(c, c->pc + 8 + (u32)((i32)(op << 8) >> 6)); return;
    case 7:
        if (op >> 24 & 1) { c->pc += 4; c->left -= c->fj; c->jumped = 1; swi(c, op >> 16 & 255); return; }  /* faellt durch */
    default: undefined(c);
    }
}

void thumb_exec(Cpu *c, u32 op) {
    u32 *r = c->r, d = op & 7, s = op >> 3 & 7, n = op >> 6 & 31;
    switch (op >> 11) {
    case 0: r[d] = nz(c, n ? lsls(c, r[s], n) : r[s]); return;
    case 1: r[d] = nz(c, lsrs(c, r[s], n ? n : 32)); return;
    case 2: r[d] = nz(c, asrs(c, r[s], n ? n : 32)); return;
    case 3: { u32 b = op >> 10 & 1 ? op >> 6 & 7 : r[op >> 6 & 7]; r[d] = op >> 9 & 1 ? subs(c, r[s], b) : adds(c, r[s], b); return; }
    case 4: r[op >> 8 & 7] = nz(c, op & 255); return;
    case 5: subs(c, r[op >> 8 & 7], op & 255); return;
    case 6: r[op >> 8 & 7] = adds(c, r[op >> 8 & 7], op & 255); return;
    case 7: r[op >> 8 & 7] = subs(c, r[op >> 8 & 7], op & 255); return;
    case 8:
        if (op >> 10 & 1) {
            u32 hd_ = d | (op >> 4 & 8), hs = op >> 3 & 15, b = hs == 15 ? (c->pc + 4) & ~1u : r[hs], a = hd_ == 15 ? c->pc + 4 : r[hd_];
            switch (op >> 8 & 3) {
            case 0: if (hd_ == 15) jump(c, a + b); else r[hd_] = a + b; return;
            case 1: subs(c, a, b); return;
            case 2: if (hd_ == 15) jump(c, b); else r[hd_] = b; return;
            default: jump_x(c, hs == 15 ? (c->pc + 4) & ~3u : b); return;
            }
        }
        switch (op >> 6 & 15) {
        case 0: r[d] = nz(c, r[d] & r[s]); return;
        case 1: r[d] = nz(c, r[d] ^ r[s]); return;
        case 2: c->left--; r[d] = nz(c, lsls(c, r[d], r[s])); return;
        case 3: c->left--; r[d] = nz(c, lsrs(c, r[d], r[s])); return;
        case 4: c->left--; r[d] = nz(c, asrs(c, r[d], r[s])); return;
        case 5: r[d] = adcs(c, r[d], r[s]); return;
        case 6: r[d] = sbcs(c, r[d], r[s]); return;
        case 7: c->left--; r[d] = nz(c, rors(c, r[d], r[s])); return;
        case 8: nz(c, r[d] & r[s]); return;
        case 9: r[d] = subs(c, 0, r[s]); return;
        case 10: subs(c, r[d], r[s]); return;
        case 11: adds(c, r[d], r[s]); return;
        case 12: r[d] = nz(c, r[d] | r[s]); return;
        case 13: c->left -= mul_time(r[d]); r[d] = nz(c, r[d] * r[s]); return;
        case 14: r[d] = nz(c, r[d] & ~r[s]); return;
        default: r[d] = nz(c, ~r[s]); return;
        }
    case 9: r[op >> 8 & 7] = ld32(c, ((c->pc + 4) & ~3u) + (op & 255) * 4); return;
    case 10: case 11: {
        u32 a = r[s] + r[op >> 6 & 7];
        switch (op >> 9 & 7) {
        case 0: st32(c, a, r[d]); return; case 1: st16(c, a, r[d]); return; case 2: st8(c, a, r[d]); return; case 3: r[d] = lds8(c, a); return;
        case 4: r[d] = ld32(c, a); return; case 5: r[d] = ld16(c, a); return; case 6: r[d] = ld8(c, a); return; default: r[d] = lds16(c, a); return;
        }
    }
    case 12: st32(c, r[s] + n * 4, r[d]); return;
    case 13: r[d] = ld32(c, r[s] + n * 4); return;
    case 14: st8(c, r[s] + n, r[d]); return;
    case 15: r[d] = ld8(c, r[s] + n); return;
    case 16: st16(c, r[s] + n * 2, r[d]); return;
    case 17: r[d] = ld16(c, r[s] + n * 2); return;
    case 18: st32(c, r[13] + (op & 255) * 4, r[op >> 8 & 7]); return;
    case 19: r[op >> 8 & 7] = ld32(c, r[13] + (op & 255) * 4); return;
    case 20: r[op >> 8 & 7] = ((c->pc + 4) & ~3u) + (op & 255) * 4; return;
    case 21: r[op >> 8 & 7] = r[13] + (op & 255) * 4; return;
    case 22: case 23:
        if ((op & 0xF00) == 0) { r[13] += op & 128 ? -(op & 127) * 4 : (op & 127) * 4; return; }
        if ((op & 0xE00) == 0x400) {                            /* PUSH */
            u32 list = (op & 255) | (op & 256) << 6;
            if (!list) { undefined(c); return; }
            r[13] -= 4 * __builtin_popcount(list);
            stm(c, r[13], list); return;
        }
        if ((op & 0xE00) == 0xC00) {                            /* POP */
            u32 list = (op & 255) | (op & 256) << 7, a = r[13];
            if (!list) { undefined(c); return; }
            r[13] += 4 * __builtin_popcount(list);
            if (list >> 15) jump(c, ldm_pc(c, a, list)); else ldm(c, a, list);
            return;
        }
        undefined(c); return;
    case 24: case 25: {
        u32 rb = op >> 8 & 7, list = op & 255, a = r[rb];
        if (!list) { undefined(c); return; }
        u32 end = a + 4 * __builtin_popcount(list);
        if (op >> 11 & 1) { r[rb] = end; ldm(c, a, list); return; }
        if (list >> rb & 1 && list & ((1u << rb) - 1)) {        /* Basis in der Liste, aber nicht zuerst: neuer Wert */
            r[rb] = end; stm(c, a, list);
        } else { stm(c, a, list); r[rb] = end; }
        return;
    }
    case 26: case 27:
        if ((op >> 8 & 15) == 15) { c->pc += 2; c->left -= c->fj; c->jumped = 1; swi(c, op & 255); return; }
        if ((op >> 8 & 15) == 14) { undefined(c); return; }
        if (cond(c, op >> 8 & 15)) jump(c, c->pc + 4 + (u32)((i32)(op << 24) >> 23));
        return;
    case 28: jump(c, c->pc + 4 + (u32)((i32)(op << 21) >> 20)); return;
    case 30: r[14] = c->pc + 4 + (u32)((i32)(op << 21) >> 9); return;
    case 31: { u32 to = r[14] + (op & 0x7FF) * 2; r[14] = (c->pc + 2) | 1; jump(c, to); return; }
    default: undefined(c);
    }
}

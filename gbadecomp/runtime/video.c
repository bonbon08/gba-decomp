/* Bildausgabe: Farben, Kanten glaetten, Raster */
#include <stdlib.h>
#include "video.h"
int smooth, lcd, raster;
static u32 lut[32768];
static int lut_kind = -1;
static void colors(void) {
    if (lut_kind == lcd) return;
    lut_kind = lcd;
    for (u32 i = 0; i < 32768; i++) {
        u32 r = i & 31, g = i >> 5 & 31, b = i >> 10 & 31;
        if (lcd) {                      /* blasser Bildschirm des Originals */
            u32 R = r * 26 + g * 4 + b * 2, G = g * 24 + b * 8, B = r * 6 + g * 4 + b * 22;
            R = (R > 960 ? 960 : R) >> 2; G = (G > 960 ? 960 : G) >> 2; B = (B > 960 ? 960 : B) >> 2;
            lut[i] = R << 16 | G << 8 | B;
        } else lut[i] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
    }
}
/* Scale2x: rundet Treppen, ohne neue Farben zu erfinden */
static u16 *twice(const u16 *in, int w, int h) {
    u16 *out = malloc((size_t)w * h * 8);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const u16 *p = in + y * w + x;
        u16 e = *p, b = y ? p[-w] : e, g = y < h - 1 ? p[w] : e, d = x ? p[-1] : e, f = x < w - 1 ? p[1] : e, *o = out + (y * 2 * w + x) * 2;
        int on = b != g && d != f;
        o[0] = on && d == b ? d : e; o[1] = on && b == f ? f : e;
        o[w * 2] = on && d == g ? d : e; o[w * 2 + 1] = on && g == f ? f : e;
    }
    return out;
}
static int even(const u16 *p, int S, int W) {
    for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) if (p[y * W + x] != *p) return 0;
    return 1;
}
void video_image(u32 **out, int *w, int *h) {
    static u32 buf[SCREEN_H * MAX_HD * SCREEN_W * MAX_HD];
    int S = screen_hd, W = SCREEN_W * S, H = SCREEN_H * S, k = 1;
    colors();
    u16 *soft = 0;
    if (smooth && S > 1) {
        u16 *n = malloc(SCREEN_W * SCREEN_H * 2);
        for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) n[y * SCREEN_W + x] = screen[(y * S + S / 2) * W + x * S + S / 2];
        for (soft = n; k * 2 <= S; k *= 2) { n = twice(soft, SCREEN_W * k, SCREEN_H * k); free(soft); soft = n; }
    }
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) {
        const u16 *p = screen + (y * W + x) * S;
        int round = soft && even(p, S, W);      /* fein gezeichnete Stellen bleiben, wie sie sind */
        for (int j = 0; j < S; j++) for (int i = 0; i < S; i++) {
            u32 c = lut[(round ? soft[(y * k + j * k / S) * SCREEN_W * k + x * k + i * k / S] : p[j * W + i]) & 0x7FFF];
            if (raster && S > 1 && (j == S - 1 || i == S - 1)) c = (c >> 1 & 0x7F7F7F) + (c >> 2 & 0x3F3F3F);
            buf[(y * S + j) * W + x * S + i] = c;
        }
    }
    free(soft);
    *out = buf; *w = W; *h = H;
}

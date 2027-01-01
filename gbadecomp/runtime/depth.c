/* 2.5D auf dem Grafikchip: ein Shader geht je Bildschirmpunkt von vorn nach hinten durch die Ebenen */
#include "depth.h"
#ifndef HANDHELD
#include <SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include "ui.h"
#include "video.h"
#define GL_FUNCS(X) \
    X(void, ActiveTexture, (GLenum)) X(void, AttachShader, (GLuint, GLuint)) X(void, BindAttribLocation, (GLuint, GLuint, const char *)) X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BindTexture, (GLenum, GLuint)) X(void, BufferData, (GLenum, GLsizeiptr, const void *, GLenum)) X(void, CompileShader, (GLuint)) X(GLuint, CreateProgram, (void)) \
    X(GLuint, CreateShader, (GLenum)) X(void, Disable, (GLenum)) X(void, DisableVertexAttribArray, (GLuint)) X(void, DrawArrays, (GLenum, GLint, GLsizei)) X(void, Enable, (GLenum)) \
    X(void, EnableVertexAttribArray, (GLuint)) X(void, GenBuffers, (GLsizei, GLuint *)) X(void, GenTextures, (GLsizei, GLuint *)) X(void, GetIntegerv, (GLenum, GLint *)) \
    X(void, GetProgramiv, (GLuint, GLenum, GLint *)) X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) X(void, GetShaderiv, (GLuint, GLenum, GLint *)) \
    X(GLint, GetUniformLocation, (GLuint, const char *)) X(GLboolean, IsEnabled, (GLenum)) X(void, LinkProgram, (GLuint)) X(void, PixelStorei, (GLenum, GLint)) \
    X(void, ShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, TexParameteri, (GLenum, GLenum, GLint)) X(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(void, Uniform1i, (GLint, GLint)) X(void, Uniform1f, (GLint, GLfloat)) X(void, Uniform2f, (GLint, GLfloat, GLfloat)) X(void, Uniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, Uniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) X(void, Uniform3fv, (GLint, GLsizei, const GLfloat *)) X(void, Uniform4fv, (GLint, GLsizei, const GLfloat *)) \
    X(void, GenFramebuffers, (GLsizei, GLuint *)) X(void, BindFramebuffer, (GLenum, GLuint)) X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) X(GLenum, CheckFramebufferStatus, (GLenum)) \
    X(void, Scissor, (GLint, GLint, GLsizei, GLsizei)) X(void, UseProgram, (GLuint)) X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) X(void, Viewport, (GLint, GLint, GLsizei, GLsizei))
#define X(ret, name, args) static ret (APIENTRY *p##name) args;
GL_FUNCS(X)
#undef X
int depth, light, depth_ready, depth_alone, depth_rows;
u32 depth_px[TILES][SCREEN_H][SCREEN_W];
u8 depth_rank[4], depth_used[TILES];
u16 depth_scroll[4];
static GLuint paint, round_off, shine, stretch, bright, map, small, layers, square, finer[2], target[4];      /* finer: die Ebenen doppelt und vierfach so fein, Kanten geglaettet */
static int desktop;
#ifdef __SWITCH__
enum { PASSES = 1 };                            /* Kanten glaetten: zweifach fein, vierfach kostet dort zu viel */
#else
enum { PASSES = 2 };
#endif
#ifdef __SWITCH__
enum { MOST_ROWS = 720 };                       /* am Fernseher waeren es 1080, mehr als doppelt so viele Punkte */
#else
enum { MOST_ROWS = 4320 };
#endif
enum { CELL = 8, MW = SCREEN_W / CELL, MH = SCREEN_H / CELL };       /* map: wo eine Ebene ueberhaupt etwas hat, in Kaestchen */
static u32 filled[TILES][MH][MW];
enum { GLOWS = 4, CW = SCREEN_W / 16, CH = SCREEN_H / 16 };
static const char *const vertex = "attribute vec2 p; varying vec2 v; void main() { v = p; gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0); }";
static const char *const pixel =
    "#ifdef GL_ES\nprecision highp float;\n#endif\n"
    "varying vec2 v; uniform sampler2D t;"
    "uniform vec4 a[8];"                                        /* von vorn nach hinten: Kachel, Tiefe, Dicke, 1 = Figuren */
    "uniform sampler2D b, m; uniform float steps, on;"
    "uniform float count, focus, sharp, fine, back; uniform vec2 cam; uniform vec3 sun, sky;"
    "const vec2 size = vec2(240.0, 160.0);"
    /* ueber den Rand hinaus wird gespiegelt: dort hat das Spiel nichts gezeichnet */
    "vec4 raw(float n, vec2 p) { p = clamp(size - abs(size - abs(p)), 0.5, 1000.0); p = min(p, size - 0.5); return texture2D(t, vec2(p.x / 240.0, (p.y + n * 160.0) / 1440.0)); }"
    "float inside(vec2 p) { vec2 b = step(vec2(0.0), p) * step(p, size); return b.x * b.y; }"
    "vec4 tex(float n, float o, vec2 p) { vec2 e = p * fine, f = floor(e - 0.5) + 0.5; vec4 c = raw(n, (f + clamp((e - f - 0.5) * sharp + 0.5, 0.0, 1.0)) / fine); return o > 0.5 ? c * inside(p) : c; }"
    "vec2 at(vec2 s, float z) { z -= focus; return (s - size * 0.5) * (1.0 + 0.012 * z) + size * 0.5 + cam * z; }"
    "vec3 lit(float n, vec2 p) { if (on < 0.5) return vec3(1.0); p = clamp(size - abs(size - abs(p)), 0.5, 1000.0); p = min(p, size - 0.5); vec3 c = texture2D(b, vec2(p.x / 240.0, (p.y + n * 160.0) / 1440.0)).rgb; return c * c * 3.0; }"
    "float some(float n, vec2 p) { p = clamp(size - abs(size - abs(p)), 0.5, 1000.0); p = min(p, size - 0.5); return texture2D(m, vec2(p.x / 240.0, (p.y + n * 160.0) / 1440.0)).a; }"
    "void main() {"
    " vec2 s = v * size; vec4 acc = vec4(0.0);"
    " for (int i = 0; i < 8; i++) {"
    "  if (float(i) >= count || acc.a > 0.99) break;"
    "  vec2 q = at(s, a[i].y); if (some(a[i].x, q) < 0.2) continue;"
    "  vec4 c = tex(a[i].x, a[i].w, q);"
    "  if (c.a > 0.004) c.rgb *= lit(a[i].x, q);"
    "  for (int k = 1; k < 15; k++) {"                           /* die Kante: dieselbe Form ein Stueck weiter hinten, dunkler */
    "   if (c.a > 0.99 || float(k) > steps) break;"
    "   float f = float(k) / steps, z = a[i].y + a[i].z * f; vec4 e = tex(a[i].x, a[i].w, at(s, z));"
    "   e *= step(0.6, e.a); e.rgb *= (0.62 - 0.27 * f) * min(sky + sun * 0.8, vec3(1.0)) + vec3(step(sun.r + sky.r, 0.01) * (0.62 - 0.27 * f));"
    "   c += e * (1.0 - c.a);"
    "  }"
    "  acc += c * (1.0 - acc.a);"
    " }"
    " if (acc.a < 0.99) { vec2 q = at(s, back); acc.rgb += raw(8.0, q).rgb * lit(8.0, q) * (1.0 - acc.a); }"
    " gl_FragColor = vec4(acc.rgb, 1.0); }";
/* Das Licht ist weich: einmal je Punkt des Spiels genuegt, am Bildschirm waeren es vierundzwanzigmal so viele. Gespeichert als Wurzel aus einem Drittel, damit auch Helles passt */
static const char *const shining =
    "#ifdef GL_ES\nprecision highp float;\n#endif\n"
    "varying vec2 v; uniform sampler2D t, m; uniform vec4 a[8]; uniform vec4 glow[4]; uniform vec3 glowc[4];"
    "uniform float count, dark, tile, deep, relief; uniform vec4 lamp; uniform vec3 sun, sky;"
    "const vec2 size = vec2(240.0, 160.0);"
    "vec4 raw(float n, vec2 p) { p = clamp(size - abs(size - abs(p)), 0.5, 1000.0); p = min(p, size - 0.5); return texture2D(t, vec2(p.x / 240.0, (p.y + n * 160.0) / 1440.0)); }"
    "float inside(vec2 p) { vec2 b = step(vec2(0.0), p) * step(p, size); return b.x * b.y; }"
    "float some(float n, vec2 p) { p = clamp(size - abs(size - abs(p)), 0.5, 1000.0); p = min(p, size - 0.5); return texture2D(m, vec2(p.x / 240.0, (p.y + n * 160.0) / 1440.0)).a; }"
    "float shadow(vec2 q, float z) {"
    " float d = 0.0;"
    " for (int j = 0; j < 8; j++) {"
    "  if (float(j) >= count) break;"
    "  float dz = z - a[j].y; if (dz < 0.05) break;"
    "  vec2 p = lamp.w < 0.5 ? q + lamp.xy * dz : mix(q, lamp.xy, dz / (z - lamp.z));"
    "  if (some(a[j].x, p) < 0.2) continue;"
    "  float r = 0.6 + dz * 0.9;"
    "  float s = raw(a[j].x, p + vec2(r, r * 0.4)).a + raw(a[j].x, p + vec2(-r * 0.4, r)).a + raw(a[j].x, p - vec2(r, r * 0.4)).a + raw(a[j].x, p + vec2(r * 0.4, -r)).a;"
    "  if (a[j].w > 0.5) s *= inside(p);"
    "  d = max(d, s * 0.25);"
    " }"
    " return d; }"
    "float grey(vec4 c) { return dot(c.rgb, vec3(0.3, 0.6, 0.1)); }"
    "vec3 lit(float n, vec2 q, float z, float relief) {"
    " vec4 l = raw(n, q - vec2(1.0, 0.0)), r = raw(n, q + vec2(1.0, 0.0)), u = raw(n, q - vec2(0.0, 1.0)), d = raw(n, q + vec2(0.0, 1.0));"
    " vec2 g = vec2(r.a - l.a, d.a - u.a) * 0.55 + vec2(grey(r) - grey(l), grey(d) - grey(u)) * 0.35;"
    " vec3 N = normalize(vec3(-g * relief, 1.0));"
    " vec3 to = lamp.w < 0.5 ? vec3(lamp.xy, 9.0) : vec3(lamp.xy - q, (z - lamp.z) * 14.0);"
    " float near = lamp.w < 0.5 ? 1.0 : 1.0 / (1.0 + dot(to.xy, to.xy) / 5000.0);"
    " vec3 c = sky + sun * near * max(dot(N, normalize(to)), 0.0) * (1.0 - 0.75 * shadow(q, z));"
    " for (int i = 0; i < 4; i++) {"
    "  vec3 w = vec3(glow[i].xy - q, (abs(z - glow[i].z) + 0.7) * 14.0);"
    "  c += glowc[i] * (glow[i].w * dark * (0.4 + 0.6 * max(dot(N, normalize(w)), 0.0)) / (1.0 + dot(w, w) / 500.0));"
    " }"
    " return c; }"
    "void main() { vec2 q = vec2(v.x, 1.0 - v.y) * size; if (some(tile, q) < 0.2) { gl_FragColor = vec4(0.0); return; } gl_FragColor = vec4(sqrt(min(lit(tile, q, deep, relief) / 3.0, 1.0)), 1.0); }";
/* Scale2x: rundet Treppen, ohne neue Farben zu erfinden */
static const char *const rounding =
    "#ifdef GL_ES\nprecision highp float;\n#endif\n"
    "varying vec2 v; uniform sampler2D t, m; uniform vec2 dots;"
    "bool same(vec4 a, vec4 b) { vec4 d = abs(a - b); return max(max(d.r, d.g), max(d.b, d.a)) < 0.002; }"
    "void main() {"
    " float some = texture2D(m, vec2(v.x, 1.0 - v.y)).a;"
    " if (some < 0.2) { gl_FragColor = vec4(0.0); return; }"
    " if (some < 0.8) { gl_FragColor = texture2D(t, vec2(v.x, 1.0 - v.y)); return; }"      /* Grundfarbe: hat keine Kanten */
    " vec2 p = vec2(v.x, 1.0 - v.y) * dots, c = floor(p) + 0.5, o = step(0.5, fract(p)) * 2.0 - 1.0;"
    " vec4 e = texture2D(t, c / dots), h = texture2D(t, (c + vec2(o.x, 0.0)) / dots), w = texture2D(t, (c + vec2(0.0, o.y)) / dots);"
    " vec4 i = texture2D(t, (c - vec2(o.x, 0.0)) / dots), j = texture2D(t, (c - vec2(0.0, o.y)) / dots);"
    " gl_FragColor = same(h, w) && !same(h, i) && !same(w, j) ? h : e; }";
/* kleiner gerechnetes Bild auf den Bildschirm ziehen */
static const char *const stretching =
    "#ifdef GL_ES\nprecision highp float;\n#endif\n"
    "varying vec2 v; uniform sampler2D t; uniform vec2 part, dot1;"
    "void main() { gl_FragColor = texture2D(t, clamp(vec2(v.x, 1.0 - v.y) * part, dot1 * 0.5, part - dot1 * 0.5)); }";
static GLuint using;
static int where(const char *name) { return pGetUniformLocation(using, name); }
static void use(GLuint p) { pUseProgram(using = p); }
static struct { GLint program, unit, tex, frame, buffer, view[4], cut[4], align, row; int blend, scissor; } was;     /* SDL merkt sich, was es eingestellt hat */
static void take(void) {
    pGetIntegerv(GL_CURRENT_PROGRAM, &was.program); pGetIntegerv(GL_ACTIVE_TEXTURE, &was.unit); pGetIntegerv(GL_ARRAY_BUFFER_BINDING, &was.buffer); pGetIntegerv(GL_VIEWPORT, was.view); pGetIntegerv(GL_SCISSOR_BOX, was.cut);
    pGetIntegerv(GL_FRAMEBUFFER_BINDING, &was.frame);
    pGetIntegerv(GL_UNPACK_ALIGNMENT, &was.align); pPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (desktop) { pGetIntegerv(GL_UNPACK_ROW_LENGTH, &was.row); pPixelStorei(GL_UNPACK_ROW_LENGTH, 0); }    /* SDL laesst hier die Zeilenlaenge seiner letzten Textur stehen */
    pActiveTexture(GL_TEXTURE0); pGetIntegerv(GL_TEXTURE_BINDING_2D, &was.tex);
    was.blend = pIsEnabled(GL_BLEND); was.scissor = pIsEnabled(GL_SCISSOR_TEST);
    pDisable(GL_BLEND); pDisable(GL_SCISSOR_TEST);
}
static void give_back(void) {
    pPixelStorei(GL_UNPACK_ALIGNMENT, was.align);
    if (desktop) pPixelStorei(GL_UNPACK_ROW_LENGTH, was.row);
    pBindTexture(GL_TEXTURE_2D, was.tex); pActiveTexture(was.unit); pBindBuffer(GL_ARRAY_BUFFER, was.buffer);
    pViewport(was.view[0], was.view[1], was.view[2], was.view[3]);
    pScissor(was.cut[0], was.cut[1], was.cut[2], was.cut[3]);
    if (was.blend) pEnable(GL_BLEND);
    if (was.scissor) pEnable(GL_SCISSOR_TEST);
    pUseProgram(was.program);
}
static GLuint program(const char *pixel) {
    GLuint p = pCreateProgram();
    GLint ok;
    char why[500] = "";
    for (int i = 0; i < 2; i++) {
        GLuint s = pCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        pShaderSource(s, 1, i ? &pixel : &vertex, 0);
        pCompileShader(s);
        pGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { pGetShaderInfoLog(s, sizeof why, 0, why); fprintf(stderr, "2.5D: %s\n", why); return 0; }
        pAttachShader(p, s);
    }
    pBindAttribLocation(p, 0, "p");
    pLinkProgram(p);
    pGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}
int depth_start(SDL_Renderer *r) {
    static const float corner[] = {0, 0, 1, 0, 0, 1, 1, 1};
    SDL_RendererInfo about;
    if (SDL_GetRendererInfo(r, &about) || strncmp(about.name, "opengl", 6) || !strcmp(about.name, "opengles")) return 0;
    desktop = !strcmp(about.name, "opengl");
#define X(ret, name, args) if (!(p##name = (ret (APIENTRY *) args)SDL_GL_GetProcAddress("gl" #name))) return 0;
    GL_FUNCS(X)
#undef X
    SDL_RenderFlush(r);
    take();
    if ((paint = program(pixel))) {
        round_off = program(rounding);
        shine = program(shining);
        stretch = program(stretching);
        pGenFramebuffers(4, target); pGenTextures(2, finer); pGenTextures(1, &bright); pGenTextures(1, &small); pGenTextures(1, &map);
        pBindTexture(GL_TEXTURE_2D, map);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, MW, MH * TILES, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        pBindTexture(GL_TEXTURE_2D, bright);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SCREEN_W, SCREEN_H * TILES, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        pBindFramebuffer(GL_FRAMEBUFFER, target[2]);
        pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bright, 0);
        if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) shine = 0;
        for (int i = 0; i < PASSES && round_off; i++) {
            pBindTexture(GL_TEXTURE_2D, finer[i]);
            pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SCREEN_W * 2 << i, SCREEN_H * TILES * 2 << i, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
            pBindFramebuffer(GL_FRAMEBUFFER, target[i]);
            pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, finer[i], 0);
            if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) round_off = 0;
        }
        pBindFramebuffer(GL_FRAMEBUFFER, was.frame);
        pGenTextures(1, &layers); pBindTexture(GL_TEXTURE_2D, layers);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SCREEN_W, SCREEN_H * TILES, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        pGenBuffers(1, &square); pBindBuffer(GL_ARRAY_BUFFER, square);
        pBufferData(GL_ARRAY_BUFFER, sizeof corner, corner, GL_STATIC_DRAW);
    }
    give_back();
    return depth_ready = paint != 0;
}
/* -- Kamera und Licht --------------------------------------------------- */
#define TURN 2.4f                              /* wie weit sich der Blick drehen laesst */
static float turn_x, turn_y, lean, focus = 2, rank_z[4] = {.5f, 1.5f, 2.5f, 3.5f}, hero_x = 120, hero_y = 90;
static float cells[CH][CW][4];                 /* leuchtende Figuren: Farbe und Tiefe, traege */
static float keep(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static void camera(void) {
    static int mx, my, held;
    int x, y, b = SDL_GetMouseState(&x, &y) & SDL_BUTTON(SDL_BUTTON_RIGHT);
    if (b && held) { turn_x = keep(turn_x + (x - mx) / 150.f, -TURN, TURN); turn_y = keep(turn_y + (y - my) / 150.f, -TURN, TURN); }
    if (SDL_GetMouseState(0, 0) & SDL_BUTTON(SDL_BUTTON_MIDDLE)) turn_x = turn_y = 0;
    held = b != 0; mx = x; my = y;
}
static void stick(float *x, float *y) {
    for (int i = 0; i < n_pads; i++) if (pads[i].gc) {
        int u = SDL_GameControllerGetAxis(pads[i].gc, SDL_CONTROLLER_AXIS_RIGHTX), v = SDL_GameControllerGetAxis(pads[i].gc, SDL_CONTROLLER_AXIS_RIGHTY);
        if (abs(u) > 6000 || abs(v) > 6000) { *x = u * TURN / 32768; *y = v * TURN / 32768; }
    }
}
void depth_hero(float *x, float *y) { *x = hero_x; *y = hero_y; }
void depth_watch(void) {            /* einmal je Bild des Spiels */
    static u16 had[4];
    int best = 0, go = 0, sum[4] = {0};
    float now[CH][CW][4] = {{{0}}}, cx = 0, cy = 0;
    for (int n = 0; n < 4; n++) {
        int d = (int)((u32)(depth_scroll[n] - had[n]) << 23) >> 23;
        had[n] = depth_scroll[n];
        if (depth_used[n] && abs(d) <= 12 && abs(d) > abs(go)) go = d;
        rank_z[n] += (depth_rank[n] + .35f + n * .15f - rank_z[n]) * .15f;
    }
    lean += (keep(go / 5.f, -1, 1) - lean) * .04f;
    for (int p = 0; p < 4; p++) if (depth_used[4 + p]) for (int y = 0; y < SCREEN_H; y += 2) for (int x = 0; x < SCREEN_W; x += 2) {      /* jeder vierte Punkt genuegt */
        u32 c = depth_px[4 + p][y][x];
        int r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255, hi = r > g ? r : g, lo = r < g ? r : g;
        if (!(c >> 24)) continue;
        sum[p]++;
        if (y > 24 && abs(x - 120) < 90) { float w = 1; cx += x * w; cy += y * w; now[0][0][3] += w; }
        if (b > hi) hi = b;
        if (b < lo) lo = b;
        if (hi < 220 || hi - lo < 90) continue;                 /* hell und kraeftig: Sterne, Muenzen, Feuer */
        float *e = now[y / 16][x / 16];
        e[0] += r / 64.f; e[1] += g / 64.f; e[2] += b / 64.f;
    }
    if (now[0][0][3] > 5) { hero_x += (cx / now[0][0][3] - hero_x) * .06f; hero_y += (cy / now[0][0][3] - hero_y) * .06f; }
    for (int p = 1; p < 4; p++) if (sum[p] > sum[best] || !best) { if (sum[p]) best = p; }      /* Rang 0 ist meist die Anzeige */
    if (sum[best]) focus += (best - focus) * .03f;
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) for (int k = 0; k < 3; k++) cells[y][x][k] += (now[y][x][k] - cells[y][x][k]) * .2f;
}
static void glows(void) {
    float v[GLOWS][4] = {{0}}, c[GLOWS][3] = {{0}};
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) {
        float *e = cells[y][x], s = e[0] + e[1] + e[2], most = fmaxf(e[0], fmaxf(e[1], e[2]));
        int at = 0;
        for (int i = 1; i < GLOWS; i++) if (v[i][3] < v[at][3]) at = i;
        if (s < 12 || s <= v[at][3]) continue;
        v[at][0] = x * 16 + 8; v[at][1] = y * 16 + 8; v[at][2] = focus; v[at][3] = s;
        for (int k = 0; k < 3; k++) c[at][k] = e[k] / most;
    }
    for (int i = 0; i < GLOWS; i++) v[i][3] = keep((v[i][3] - 12) / 100, 0, 1);
    pUniform4fv(where("glow"), GLOWS, v[0]); pUniform3fv(where("glowc"), GLOWS, c[0]);
}
void depth_sun(float l[8], float *how_dark) {
    /* Tageslauf in zwei Minuten: Richtung, Sonne, Himmel */
    static const float day[5][8] = {{-7, -5, .62f, .40f, .26f, .50f, .46f, .54f}, {-2, -7, .62f, .60f, .54f, .50f, .52f, .56f}, {5, -6, .64f, .56f, .44f, .48f, .50f, .54f}, {8, -4, .66f, .34f, .22f, .44f, .36f, .46f}, {-4, -6, .16f, .20f, .34f, .24f, .28f, .46f}};
    float dark = .25f;
    memcpy(l, day[1], 8 * sizeof *l); l[0] = -4.5f; l[1] = -6;
    if (light == LIGHT_DAY) {
        float f = SDL_GetTicks() % 120000 / 24000.f;
        int i = (int)f % 5;
        f -= (int)f; f = f * f * (3 - 2 * f);
        for (int k = 0; k < 8; k++) l[k] = day[i][k] + (day[(i + 1) % 5][k] - day[i][k]) * f;
        dark = keep(1.5f - (l[5] + l[6]) * 1.5f, .1f, 1);
    } else if (light == LIGHT_LAMP) {
        static const float night[8] = {0, 0, 1.25f, 1.0f, .68f, .22f, .25f, .42f};
        memcpy(l, night, sizeof night); l[0] = hero_x; l[1] = hero_y - 26; dark = 1;
    } else if (light == LIGHT_OFF) { memset(l + 2, 0, 6 * sizeof *l); dark = 0; }
    *how_dark = dark;
}
static void lights(void) {
    float l[8], dark;
    depth_sun(l, &dark);
    pUniform4f(where("lamp"), l[0], l[1], focus - 2.5f, light == LIGHT_LAMP);
    pUniform3f(where("sun"), l[2], l[3], l[4]); pUniform3f(where("sky"), l[5], l[6], l[7]);
    pUniform1f(where("dark"), dark);
}
/* Welche Kaestchen einer Ebene etwas enthalten, mit Umgebung: Kanten und Schatten reichen bis zu wide Kaestchen weit */
static void find_filled(int n, int wide) {
    u8 has[MH][MW], row[MH][MW];
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
        u32 any = 0;
        for (int j = 0; j < CELL; j++) for (int i = 0; i < CELL; i++) any |= depth_px[n][y * CELL + j][x * CELL + i];
        has[y][x] = any != 0;
    }
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
        row[y][x] = 0;
        for (int i = x < wide ? 0 : x - wide; i <= x + wide && i < MW; i++) row[y][x] |= has[y][i];
    }
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
        int any = 0;
        for (int j = y < wide ? 0 : y - wide; j <= y + wide && j < MH; j++) any |= row[j][x];
        filled[n][y][x] = any ? 0xFFFFFFFF : 0;
    }
}
/* Kommt der Grafikchip nicht mit, wird das Bild in Stufen kleiner gerechnet und hochgezogen; hilft auch das nicht, liegt es nicht an ihm.
   Ab und zu wird die naechstfeinere Stufe wieder versucht, nach jedem Fehlschlag seltener */
extern const char *ui_script;
float depth_fine(void) {
    static const float part[] = {1, .8f, .65f, .5f};
    static u64 last, wait_until, span;
    static double first;
    static int level, n, trying, patience = 60;
    u64 now = SDL_GetPerformanceCounter(), f = SDL_GetPerformanceFrequency(), gap = now - last;
    last = now;
    if (input_warp || ui_script || gap > f / 3) { n = 0; span = 0; return part[level]; }
    if (n++ >= 0) span += gap;
    if (n < 24) return part[level];
    double ms = span * 1000.0 / f / n;
    n = -6; span = 0;                            /* die ersten Bilder einer neuen Stufe zaehlen nicht */
    if (ms > 18.5) {
        if (trying) { level++; trying = 0; if (patience < 3600) patience *= 3; wait_until = now + patience * f; }
        else if (now < wait_until && !level) ;
        else if (level < 3) { if (!level) first = ms; level++; wait_until = now + patience * f; }
        else if (ms > first * .9) { level = 0; wait_until = now + 300 * f; }
    } else {
        trying = 0;
        if (level && now > wait_until) { level--; trying = 1; }
    }
    return part[level];
}
void depth_picture(SDL_Renderer *r, const SDL_FRect *dst, int moved) {
    static int lit_by = -1;
    static const float reach[DEPTH_N] = {0, 2.5f, 4.5f, 7.5f};
    static int had_fine;
    GLint other, other2;
    int w, h, n = 0, dw = (int)(dst->w + .5f), dh = (int)(dst->h + .5f);
    float a[8][4] = {{0}}, sx = 0, sy = 0;
    camera(); stick(&sx, &sy);
    if (moved) depth_watch();
    for (int i = 0; i < 8; i++) if (depth_used[i]) {
        float it[4] = {i, i < 4 ? rank_z[i] : i - 4, i < 4 ? .5f : .3f, i >= 4};
        int k = n++;
        for (; k > 0 && a[k - 1][1] > it[1]; k--) memcpy(a[k], a[k - 1], sizeof it);
        memcpy(a[k], it, sizeof it);
    }
    SDL_GetRendererOutputSize(r, &w, &h);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    SDL_RenderFlush(r);
    take();
    pBindBuffer(GL_ARRAY_BUFFER, square); pEnableVertexAttribArray(0); pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    pBindTexture(GL_TEXTURE_2D, layers);
    int on[TILES], tiles = 0;                   /* nur was vorkommt, hochladen und rechnen */
    for (int i = 0; i < n; i++) on[tiles++] = (int)a[i][0];
    on[tiles++] = 8;
    float cx = keep(.28f + turn_x + sx + lean * .6f, -TURN, TURN) * reach[depth], cy = keep(-.35f + turn_y + sy, -TURN, TURN) * reach[depth];
    static int was_wide;
    int wide = (int)ceilf((fmaxf(fabsf(cx), fabsf(cy)) * .5f + 2.5f) / CELL);
    pActiveTexture(GL_TEXTURE0 + 2); pGetIntegerv(GL_TEXTURE_BINDING_2D, &other2); pBindTexture(GL_TEXTURE_2D, map);
    if (moved || wide != was_wide) {
        for (int i = 0; i + 1 < tiles; i++) find_filled(on[i], wide);
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) filled[8][y][x] = 0x80808080;
        pTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, MW, MH * TILES, GL_RGBA, GL_UNSIGNED_BYTE, filled);
        was_wide = wide;
    }
    pActiveTexture(GL_TEXTURE0);
    if (moved) for (int i = 0; i < tiles; i++) pTexSubImage2D(GL_TEXTURE_2D, 0, 0, SCREEN_H * on[i], SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, depth_px[on[i]]);
    pEnable(GL_SCISSOR_TEST);
    int fine = smooth && round_off ? 2 << (PASSES - 1) : 1;
    if (fine > 1 && (moved || !had_fine)) {
        use(round_off); pUniform1i(where("t"), 0); pUniform1i(where("m"), 2);
        for (int i = 0; i < PASSES; i++) {
            pBindFramebuffer(GL_FRAMEBUFFER, target[i]); pBindTexture(GL_TEXTURE_2D, i ? finer[0] : layers);
            pViewport(0, 0, SCREEN_W * 2 << i, SCREEN_H * TILES * 2 << i);
            pUniform2f(where("dots"), SCREEN_W << i, SCREEN_H * TILES << i);
            for (int k = 0; k < tiles; k++) { pScissor(0, SCREEN_H * on[k] * 2 << i, SCREEN_W * 2 << i, SCREEN_H * 2 << i); pDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
        }
    }
    had_fine = fine > 1;
    int shining_on = light != LIGHT_OFF && shine;
    if (shining_on && (moved || lit_by != light)) {
        pBindFramebuffer(GL_FRAMEBUFFER, target[2]); pBindTexture(GL_TEXTURE_2D, layers);
        use(shine); pUniform1i(where("t"), 0); pUniform1i(where("m"), 2); pUniform4fv(where("a"), 8, a[0]); pUniform1f(where("count"), n);
        lights(); glows();
        for (int k = 0; k < tiles; k++) {
            pViewport(0, SCREEN_H * on[k], SCREEN_W, SCREEN_H); pScissor(0, SCREEN_H * on[k], SCREEN_W, SCREEN_H);
            pUniform1f(where("tile"), on[k]); pUniform1f(where("deep"), k < n ? a[k][1] : 4.6f); pUniform1f(where("relief"), k < n);
            pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
    lit_by = light;
    pDisable(GL_SCISSOR_TEST);
    static float part = 1;
    static int sw, sh;
    if (moved) part = depth_fine();
    int rh = (int)(fminf(dh, MOST_ROWS) * part), rw = dh ? (int)((float)dw * rh / dh) : dw;
    int less = stretch && rh < dh;
    if (less && (sw < rw || sh < rh)) {
        pBindTexture(GL_TEXTURE_2D, small);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, sw = rw, sh = rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        pBindFramebuffer(GL_FRAMEBUFFER, target[3]);
        pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, small, 0);
        if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) stretch = less = 0;
    }
    if (!less) rw = dw, rh = dh;
    depth_rows = rh;
    pBindFramebuffer(GL_FRAMEBUFFER, less ? target[3] : (GLuint)was.frame);
    pActiveTexture(GL_TEXTURE0 + 1); pGetIntegerv(GL_TEXTURE_BINDING_2D, &other); pBindTexture(GL_TEXTURE_2D, bright); pActiveTexture(GL_TEXTURE0);
    pBindTexture(GL_TEXTURE_2D, fine > 1 ? finer[PASSES - 1] : layers);
    if (less) pViewport(0, 0, rw, rh); else pViewport((int)dst->x, h - (int)dst->y - dh, dw, dh);
    use(paint);
    pUniform1i(where("t"), 0); pUniform1i(where("b"), 1); pUniform1i(where("m"), 2); pUniform1f(where("on"), shining_on);
    pUniform4fv(where("a"), 8, a[0]);
    /* Scheiben je Kante: so viele, wie man am Bildschirm unterscheiden kann */
    pUniform1f(where("steps"), keep(ceilf(sqrtf(cx * cx + cy * cy) * .5f * 1.6f), 2, 14));
    pUniform1f(where("count"), n); pUniform1f(where("focus"), focus); pUniform1f(where("back"), 4.6f); pUniform1f(where("sharp"), keep(rh / (float)SCREEN_H / fine, 1, 12)); pUniform1f(where("fine"), fine);
    pUniform2f(where("cam"), cx, cy);
    lights();
    pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (less) {
        pBindFramebuffer(GL_FRAMEBUFFER, was.frame); pBindTexture(GL_TEXTURE_2D, small);
        pViewport((int)dst->x, h - (int)dst->y - dh, dw, dh);
        use(stretch); pUniform1i(where("t"), 0); pUniform2f(where("part"), (float)rw / sw, (float)rh / sh); pUniform2f(where("dot1"), 1.f / sw, 1.f / sh);
        pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    pActiveTexture(GL_TEXTURE0 + 2); pBindTexture(GL_TEXTURE_2D, other2);
    pActiveTexture(GL_TEXTURE0 + 1); pBindTexture(GL_TEXTURE_2D, other); pActiveTexture(GL_TEXTURE0);
    if (desktop) pDisableVertexAttribArray(0);
    give_back();
}
#endif

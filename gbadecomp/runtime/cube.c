/* 3D-Modus auf dem Grafikchip. Fuer 8 mal 8 Bildpunkte gibt es ein festes Gitter; der Eckpunkt-Shader holt sich Farbe und Hoehe jedes Punktes aus
   Texturen und macht daraus die Vorderseite eines Wuerfels und die zwei Seiten, die man sehen kann. So muss der Prozessor keine Wuerfel bauen */
#include "cube.h"
#ifndef NO_CUBE
#include <SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include "depth.h"
#include "ui.h"
#include "video.h"
#define GL_FUNCS(X) \
    X(void, ActiveTexture, (GLenum)) X(void, AttachShader, (GLuint, GLuint)) X(void, BindAttribLocation, (GLuint, GLuint, const char *)) X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BindFramebuffer, (GLenum, GLuint)) X(void, BindRenderbuffer, (GLenum, GLuint)) X(void, BindTexture, (GLenum, GLuint)) X(void, BindVertexArray, (GLuint)) X(void, BlendFunc, (GLenum, GLenum)) \
    X(void, BlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) X(void, BufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(GLenum, CheckFramebufferStatus, (GLenum)) X(void, Clear, (GLbitfield)) X(void, ColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) X(void, CompileShader, (GLuint)) X(GLuint, CreateProgram, (void)) X(GLuint, CreateShader, (GLenum)) \
    X(void, DepthFunc, (GLenum)) X(void, DepthMask, (GLboolean)) X(void, Disable, (GLenum)) X(void, DrawArrays, (GLenum, GLint, GLsizei)) X(void, DrawBuffer, (GLenum)) \
    X(void, DrawElementsInstanced, (GLenum, GLsizei, GLenum, const void *, GLsizei)) X(void, Enable, (GLenum)) X(void, EnableVertexAttribArray, (GLuint)) X(void, FramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint)) \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) X(void, GenBuffers, (GLsizei, GLuint *)) X(void, GenFramebuffers, (GLsizei, GLuint *)) X(void, GenRenderbuffers, (GLsizei, GLuint *)) X(void, GenTextures, (GLsizei, GLuint *)) X(void, GenVertexArrays, (GLsizei, GLuint *)) \
    X(void, GetIntegerv, (GLenum, GLint *)) X(void, GetProgramiv, (GLuint, GLenum, GLint *)) X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) X(void, GetShaderiv, (GLuint, GLenum, GLint *)) \
    X(GLint, GetUniformLocation, (GLuint, const char *)) X(GLboolean, IsEnabled, (GLenum)) X(void, LinkProgram, (GLuint)) X(void, PixelStorei, (GLenum, GLint)) X(void, ReadBuffer, (GLenum)) \
    X(void, RenderbufferStorageMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei)) X(void, ShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) \
    X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) X(void, TexParameteri, (GLenum, GLenum, GLint)) \
    X(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) X(void, Uniform1i, (GLint, GLint)) X(void, Uniform1f, (GLint, GLfloat)) X(void, Uniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, Uniform3f, (GLint, GLfloat, GLfloat, GLfloat)) X(void, Uniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) X(void, UniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *)) \
    X(void, UseProgram, (GLuint)) X(void, VertexAttribDivisor, (GLuint, GLuint)) X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) X(void, Viewport, (GLint, GLint, GLsizei, GLsizei))
#define X(ret, name, args) static ret (APIENTRY *p##name) args;
GL_FUNCS(X)
#undef X
int cube, cube_mod, cube_ready;
enum { CELL = 8, MW = SCREEN_W / CELL, MH = SCREEN_H / CELL, FACES = CELL * CELL * 3, SHADOW = 2048 };
enum { FAR_AWAY = 420 };                        /* Abstand der Kamera in Bildpunkten */
static GLuint voxels, wall, backdrop, stretch, grid[3], vao, colors, heights, shade, shade_to, ms[2], ms_to, plain, plain_to;
static int made_w, made_h, samples;
/* Farbe und Hoehe; die Kacheln liegen uebereinander wie in 2.5D */
#define FETCH "vec4 get(sampler2D s, float n, vec2 c) { return texture2DLod(s, vec2((c.x + 0.5) / 240.0, (c.y + n * 160.0 + 0.5) / 1440.0), 0.0); }"
static const char *const voxel_v =
    "#version 120\n"
    "attribute vec4 p; attribute vec3 c;"
    "uniform sampler2D t, h; uniform mat4 view, sunview; uniform vec3 eye, mid; uniform vec2 lay;"
    "varying vec4 color; varying vec3 N, at; varying vec4 sh;"
    FETCH
    "vec4 high(vec2 q) { if (q.x < 0.0 || q.y < 0.0 || q.x > 239.0 || q.y > 159.0) return vec4(0.0); return get(h, c.x, q) * vec4(63.75, 63.75, 1.0, 63.75); }"     /* vorn, hinten, da?, Woelbung */
    "void main() {"
    " vec2 q = c.yz * 8.0 + p.xy, e = vec2(mod(p.w, 2.0), floor(p.w * 0.5));"
    " vec4 o = high(q); vec3 w = vec3(0.0);"
    " gl_Position = vec4(2.0, 2.0, 2.0, 1.0); color = vec4(0.0); N = at = w; sh = vec4(0.0);"
    " if (o.b < 0.5) return;"
    " color = get(t, c.x, q);"
    " if (p.z < 0.5) {"
    "  w = vec3(q + e, o.r);"
    "  vec4 l = high(q - vec2(1.0, 0.0)), r = high(q + vec2(1.0, 0.0)), u = high(q - vec2(0.0, 1.0)), d = high(q + vec2(0.0, 1.0));"
    "  if (q.x < 0.5) l = o; if (q.x > 238.5) r = o; if (q.y < 0.5) u = o; if (q.y > 158.5) d = o;"
    "  N = normalize(vec3(l.a - r.a, d.a - u.a, -2.6));"
    " } else {"
    "  if (color.a < 0.5) return;"
    "  vec2 s = (q + 0.5 - mid.xy) * lay.y, way = p.z < 1.5 ? vec2(eye.x > s.x ? 1.0 : -1.0, 0.0) : vec2(0.0, -eye.y > s.y ? 1.0 : -1.0);"
    "  vec4 b = high(q + way); float to = b.b < 0.5 ? o.g : min(b.r, o.g);"
    "  if (to <= o.r) return;"
    "  vec2 far = q + max(way, vec2(0.0));"
    "  w = p.z < 1.5 ? vec3(far.x, q.y + e.x, mix(o.r, to, e.y)) : vec3(q.x + e.x, far.y, mix(o.r, to, e.y));"
    "  N = vec3(way.x, -way.y, 0.0);"
    "  for (int i = 1; i < 5; i++) {"                     /* gemalte Umrisse gaeben schwarze Kloetze: die Seite nimmt die Farbe, die innen daneben liegt */
    "   if (max(color.r, max(color.g, color.b)) > 0.3) break;"
    "   vec2 k = q - way * float(i); if (high(k).b < 0.5) break;"
    "   vec4 v = get(t, c.x, k); if (v.a > 0.9 && max(v.r, max(v.g, v.b)) > 0.3) color = vec4(v.rgb * 0.85, 1.0);"
    "  }"
    " }"
    " at = vec3((w.x - mid.x) * lay.y, (mid.y - w.y) * lay.y, w.z + lay.x - mid.z);"
    " gl_Position = view * vec4(at, 1.0); sh = sunview * vec4(at + N * 0.8, 1.0);"
    "}";
#define LIGHT \
    "uniform sampler2DShadow s; uniform vec3 to, sun, sky; uniform vec4 lamp; uniform float on;" \
    "vec3 lit(vec3 n, vec3 at, vec4 sh) {" \
    " if (on < 0.5) return vec3(0.62 + 0.38 * abs(n.z) + 0.12 * n.y);" \
    " vec3 q = sh.xyz * 0.5 + 0.5; float f = 0.0; float d = dot(n, to);" \
    " if (d > 0.0) { f = 0.0; for (int i = 0; i < 9; i++) f += shadow2D(s, vec3(q.xy + (vec2(mod(float(i), 3.0), floor(float(i) / 3.0)) - 1.0) / 1100.0, q.z - 0.0012)).r; f /= 9.0; }" \
    " vec3 r = sky * (0.86 + 0.14 * n.y) + sun * max(d, 0.0) * f;" \
    " if (lamp.w > 0.5) { vec3 a = lamp.xyz - at; r += vec3(1.25, 1.0, 0.68) * (0.25 + 0.75 * max(dot(n, normalize(a)), 0.0)) / (1.0 + dot(a, a) / 4200.0); }" \
    " return r; }"
static const char *const voxel_f =
    "#version 120\n"
    "varying vec4 color; varying vec3 N, at; varying vec4 sh;" LIGHT
    "void main() { if (color.a < 0.02) discard; gl_FragColor = vec4(color.rgb * lit(normalize(N), at, sh), color.a); }";
/* Ebenen ohne Loecher sind eine Wand; ueber den Rand hinaus geht sie gespiegelt weiter */
static const char *const wall_v =
    "#version 120\n"
    "attribute vec4 p; uniform mat4 view, sunview; uniform vec3 mid; uniform vec2 lay; varying vec2 q; varying vec3 at; varying vec4 sh;"
    "void main() { q = vec2(mod(p.w, 2.0), floor(p.w * 0.5)) * vec2(8160.0, 5440.0) - vec2(3960.0, 2640.0); at = vec3((q.x - mid.x) * lay.y, (mid.y - q.y) * lay.y, lay.x - mid.z); gl_Position = view * vec4(at, 1.0); sh = sunview * vec4(at + vec3(0.0, 0.0, -0.8), 1.0); }";
static const char *const wall_f =
    "#version 120\n"
    "uniform sampler2D t; uniform float tile; varying vec2 q; varying vec3 at; varying vec4 sh;" LIGHT
    "void main() { vec2 k = mod(q, vec2(480.0, 320.0)); k = min(k, vec2(479.99, 319.99) - k); k = clamp(floor(k), vec2(0.0), vec2(239.0, 159.0)) + 0.5;"
    " vec4 c = texture2D(t, vec2(k.x / 240.0, (k.y + tile * 160.0) / 1440.0)); if (c.a < 0.02) discard; vec2 o = max(vec2(0.0), max(-q, q - vec2(240.0, 160.0))); gl_FragColor = vec4(c.rgb * lit(vec3(0.0, 0.0, -1.0), at, sh) * (1.0 - 0.6 * smoothstep(0.0, 420.0, length(o))), c.a); }";
static const char *const screen_v = "#version 120\nattribute vec4 p; varying vec2 v; void main() { v = vec2(mod(p.w, 2.0), floor(p.w * 0.5)); gl_Position = vec4(v * 2.0 - 1.0, 0.0, 1.0); }";
static const char *const backdrop_f =
    "#version 120\n"
    "uniform sampler2D t; uniform vec3 tint; varying vec2 v; void main() { gl_FragColor = vec4(texture2D(t, vec2(0.5, (1280.5 + (1.0 - v.y) * 159.0) / 1440.0)).rgb * tint, 1.0); }";
static const char *const stretch_f = "#version 120\nuniform sampler2D t; varying vec2 v; void main() { gl_FragColor = vec4(texture2D(t, v).rgb, 1.0); }";
static GLuint using;
static int where(const char *name) { return pGetUniformLocation(using, name); }
static void use(GLuint p) { pUseProgram(using = p); }
static GLuint program(const char *v, const char *f) {
    GLuint p = pCreateProgram();
    GLint ok;
    char why[600] = "";
    for (int i = 0; i < 2; i++) {
        GLuint s = pCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        pShaderSource(s, 1, i ? &f : &v, 0);
        pCompileShader(s);
        pGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { pGetShaderInfoLog(s, sizeof why, 0, why); fprintf(stderr, "3D-Modus: %s\n", why); return 0; }
        pAttachShader(p, s);
    }
    pBindAttribLocation(p, 0, "p"); pBindAttribLocation(p, 1, "c");
    pLinkProgram(p);
    pGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}
/* SDL merkt sich, was es eingestellt hat */
static struct { GLint program, unit, tex[3], frame, buffer, array, view[4], align, row, src, dst; int blend, scissor; } was;
static void take(void) {
    pGetIntegerv(GL_CURRENT_PROGRAM, &was.program); pGetIntegerv(GL_ACTIVE_TEXTURE, &was.unit); pGetIntegerv(GL_ARRAY_BUFFER_BINDING, &was.buffer); pGetIntegerv(GL_VERTEX_ARRAY_BINDING, &was.array);
    pGetIntegerv(GL_VIEWPORT, was.view); pGetIntegerv(GL_FRAMEBUFFER_BINDING, &was.frame); pGetIntegerv(GL_BLEND_SRC_RGB, &was.src); pGetIntegerv(GL_BLEND_DST_RGB, &was.dst);
    pGetIntegerv(GL_UNPACK_ALIGNMENT, &was.align); pPixelStorei(GL_UNPACK_ALIGNMENT, 4); pGetIntegerv(GL_UNPACK_ROW_LENGTH, &was.row); pPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    for (int i = 2; i >= 0; i--) { pActiveTexture(GL_TEXTURE0 + i); pGetIntegerv(GL_TEXTURE_BINDING_2D, &was.tex[i]); }
    was.blend = pIsEnabled(GL_BLEND); was.scissor = pIsEnabled(GL_SCISSOR_TEST);
    pDisable(GL_BLEND); pDisable(GL_SCISSOR_TEST);
}
static void give_back(void) {
    pDisable(GL_DEPTH_TEST); pBindVertexArray(was.array); pBindBuffer(GL_ARRAY_BUFFER, was.buffer); pBindFramebuffer(GL_FRAMEBUFFER, was.frame);
    pPixelStorei(GL_UNPACK_ALIGNMENT, was.align); pPixelStorei(GL_UNPACK_ROW_LENGTH, was.row);
    for (int i = 2; i >= 0; i--) { pActiveTexture(GL_TEXTURE0 + i); pBindTexture(GL_TEXTURE_2D, was.tex[i]); }
    pActiveTexture(was.unit); pViewport(was.view[0], was.view[1], was.view[2], was.view[3]);
    pUseProgram(was.program); pBlendFunc(was.src, was.dst);
    if (was.blend) pEnable(GL_BLEND); else pDisable(GL_BLEND);
    if (was.scissor) pEnable(GL_SCISSOR_TEST);
}
static GLuint texture(int w, int h, GLint inside, GLenum format, GLenum type, GLint filter) {
    GLuint t;
    pGenTextures(1, &t); pBindTexture(GL_TEXTURE_2D, t);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    pTexImage2D(GL_TEXTURE_2D, 0, inside, w, h, 0, format, type, 0);
    return t;
}
int cube_start(SDL_Renderer *r) {
    SDL_RendererInfo about;
    GLint units = 0;
    if (!cube_mod || SDL_GetRendererInfo(r, &about) || strcmp(about.name, "opengl")) return 0;
#define X(ret, name, args) if (!(p##name = (ret (APIENTRY *) args)SDL_GL_GetProcAddress("gl" #name))) return 0;
    GL_FUNCS(X)
#undef X
    pGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &units);
    if (units < 2) return 0;
    SDL_RenderFlush(r);
    take();
    voxels = program(voxel_v, voxel_f); wall = program(wall_v, wall_f); backdrop = program(screen_v, backdrop_f); stretch = program(screen_v, stretch_f);
    if (voxels && wall && backdrop && stretch) {
        static u8 corner[FACES][4][4];
        static u16 index[FACES][6];
        for (int i = 0; i < FACES; i++) {
            for (int k = 0; k < 4; k++) { u8 v[4] = {i / 3 % CELL, i / 3 / CELL, i % 3, k}; memcpy(corner[i][k], v, 4); }
            static const u8 order[6] = {0, 1, 2, 2, 1, 3};
            for (int k = 0; k < 6; k++) index[i][k] = i * 4 + order[k];
        }
        pGenVertexArrays(1, &vao); pBindVertexArray(vao); pGenBuffers(3, grid);
        pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, grid[1]); pBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof index, index, GL_STATIC_DRAW);
        pBindBuffer(GL_ARRAY_BUFFER, grid[0]); pBufferData(GL_ARRAY_BUFFER, sizeof corner, corner, GL_STATIC_DRAW);
        pEnableVertexAttribArray(0); pVertexAttribPointer(0, 4, GL_UNSIGNED_BYTE, GL_FALSE, 0, 0);
        pEnableVertexAttribArray(1); pVertexAttribDivisor(1, 1);
        pActiveTexture(GL_TEXTURE0);
        colors = texture(SCREEN_W, SCREEN_H * TILES, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST);
        heights = texture(SCREEN_W, SCREEN_H * TILES, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST);
        shade = texture(SHADOW, SHADOW, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_LINEAR);
        pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        pGenFramebuffers(1, &shade_to); pBindFramebuffer(GL_FRAMEBUFFER, shade_to);
        pFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shade, 0); pDrawBuffer(GL_NONE); pReadBuffer(GL_NONE);
        cube_ready = pCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        pGenFramebuffers(1, &ms_to); pGenRenderbuffers(2, ms); pGenFramebuffers(1, &plain_to);
        pGetIntegerv(GL_MAX_SAMPLES, &samples);
        if (samples > 4) samples = 4;
    }
    give_back();
    return cube_ready;
}
/* -- Kamera ------------------------------------------------------------- */
static float yaw = .36f, pitch = .24f, zoom = 1.12f, lean;
static float keep(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
void cube_view(int n) {
    static const float v[VIEW_N][3] = {{.36f, .24f, 1.12f}, {0, 0, 1}, {1.05f, .16f, 1.25f}, {.12f, .95f, 1.25f}};
    yaw = v[n][0]; pitch = v[n][1]; zoom = v[n][2];
}
void cube_wheel(int n) { zoom = keep(zoom * powf(.92f, n), .35f, 2.6f); }
static void camera(void) {
    static int mx, my, held, pressed;
    static u32 last;
    int x, y, all = SDL_GetMouseState(&x, &y), b = all & SDL_BUTTON(SDL_BUTTON_RIGHT), reset = all & SDL_BUTTON(SDL_BUTTON_MIDDLE);
    u32 now = SDL_GetTicks();
    float s = keep((now - last) / 1000.f, 0, .1f);
    last = now;
    if (b && held) { yaw -= (x - mx) * .006f; pitch += (y - my) * .006f; }
    held = b != 0; mx = x; my = y;
    for (int i = 0; i < n_pads; i++) if (pads[i].gc) {
        int u = SDL_GameControllerGetAxis(pads[i].gc, SDL_CONTROLLER_AXIS_RIGHTX), v = SDL_GameControllerGetAxis(pads[i].gc, SDL_CONTROLLER_AXIS_RIGHTY);
        if (abs(u) > 7000) yaw += u / 32768.f * 1.8f * s;
        if (abs(v) > 7000) pitch -= v / 32768.f * 1.4f * s;
        reset |= SDL_GameControllerGetButton(pads[i].gc, SDL_CONTROLLER_BUTTON_RIGHTSTICK);
    }
    if (reset && !pressed) cube_view(set.cube_view);
    pressed = reset != 0;
    yaw = keep(yaw, -1.3f, 1.3f); pitch = keep(pitch, -.5f, 1.25f);
}
/* -- Form: aus dem Abstand zum Rand der Figur wird eine Woelbung ---------- */
static u8 form[SCREEN_H][SCREEN_W][4];
static int shape(int n) {                     /* Ergebnis: wie viele Punkte die Ebene hat */
    enum { MOST = 30, DEEP = 19 };              /* Abstand in Dritteln; Dicke einer Ebene */
    static u8 d[SCREEN_H + 2][SCREEN_W + 2], wide[SCREEN_H + 2][SCREEN_W + 2], left[SCREEN_H + 2][SCREEN_W + 2];
    static float curve[2][MOST + 1];
    int have = 0, figure = n >= 4;
    if (!curve[0][MOST]) for (int k = 0; k < 2; k++) for (int i = 0; i <= MOST; i++) { float R = k ? 6 : 3, a = keep((i - 1.5f) / 3, 0, R); curve[k][i] = sqrtf(2 * R * a - a * a); }
    memset(d, MOST, sizeof d);                 /* jenseits des Bildrands geht es weiter */
    for (int y = 1; y <= SCREEN_H; y++) for (int x = 1; x <= SCREEN_W; x++) {
        if (!(depth_px[n][y - 1][x - 1] >> 24)) { d[y][x] = 0; continue; }
        int a = d[y - 1][x] + 3, b = d[y][x - 1] + 3, c = d[y - 1][x - 1] + 4, e = d[y - 1][x + 1] + 4, v = MOST;
        if (a < v) v = a; if (b < v) v = b; if (c < v) v = c; if (e < v) v = e;
        d[y][x] = v; have++;
    }
    for (int y = SCREEN_H; y; y--) for (int x = SCREEN_W; x; x--) {
        int a = d[y + 1][x] + 3, b = d[y][x + 1] + 3, c = d[y + 1][x + 1] + 4, e = d[y + 1][x - 1] + 4, v = d[y][x];
        if (!v) continue;
        if (a < v) v = a; if (b < v) v = b; if (c < v) v = c; if (e < v) v = e;
        d[y][x] = v;
    }
    /* Wie breit ist das Ding an dieser Stelle? Der groesste Kreis, der hineinpasst und den Punkt bedeckt. Duennes wird auch nicht tief */
    if (!figure) {
        memcpy(wide, d, sizeof d);
        for (int i = 0; i < (int)sizeof d; i++) left[0][i] = d[0][i] ? d[0][i] * 3 / 2 + 2 : 0;           /* bis in rechtwinklige Ecken */
#define FROM(Y, X, step) if (left[Y][X] > step && wide[Y][X] > wide[y][x]) { wide[y][x] = wide[Y][X]; left[y][x] = left[Y][X] - step; }
        for (int y = 1; y <= SCREEN_H; y++) for (int x = 1; x <= SCREEN_W; x++) if (d[y][x]) { FROM(y - 1, x, 3) FROM(y, x - 1, 3) FROM(y - 1, x - 1, 4) FROM(y - 1, x + 1, 4) }
        for (int y = SCREEN_H; y; y--) for (int x = SCREEN_W; x; x--) if (d[y][x]) { FROM(y + 1, x, 3) FROM(y, x + 1, 3) FROM(y + 1, x + 1, 4) FROM(y + 1, x - 1, 4) }
#undef FROM
        for (int k = 0; k < 2; k++) {          /* und die Nachbarn mitnehmen, sonst fransen schraege Kanten aus */
            memcpy(left, wide, sizeof wide);
            for (int y = 1; y <= SCREEN_H; y++) for (int x = 1; x <= SCREEN_W; x++) if (d[y][x]) {
                int v = 0;
                for (int b = -1; b < 2; b++) for (int a = -1; a < 2; a++) if (left[y + b][x + a] > v) v = left[y + b][x + a];
                wide[y][x] = v;
            }
        }
    }
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) {
        u8 *o = form[y][x];
        int v = d[y + 1][x + 1];
        if (!v) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
        float h = curve[figure][v], step = floorf(h + .5f);
        int front, back;
        if (figure) front = 6 - step, back = 6 + (step < 1 ? 1 : step);
        else {
            int t = wide[y + 1][x + 1];
            t = t < 5 ? 3 : t < 9 ? 7 : t < 14 ? 11 : t < 19 ? 15 : DEEP;      /* wenige Stufen: ruhige Flaechen */
            front = (DEEP - t) / 2; back = front + t;
            front += (int)((t > 10 ? 3 : t / 4) * (3 - step) / 3);
        }
        o[0] = front * 4; o[1] = back * 4; o[2] = 255; o[3] = (u8)(h * 4);      /* in Vierteln */
    }
    return have;
}
/* -- Zeichnen ------------------------------------------------------------ */
typedef struct { int tile, flat, first, n; float z; } Layer;
static void look(float *m, float yaw, float pitch, float away, float fx, float fy) {      /* z zeigt vom Betrachter weg */
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch), near = 20, far = 4000, A = (far + near) / (far - near), B = -2 * far * near / (far - near);
    /* Kamera um die Mitte drehen: nach rechts und nach oben */
    float X[3] = {cy, 0, sy}, Z[3] = {-sy * cp, -sp, cy * cp}, Y[3] = {-sy * sp, cp, cy * sp};
    float row[4][4] = {{X[0] * fx, X[1] * fx, X[2] * fx, 0}, {Y[0] * fy, Y[1] * fy, Y[2] * fy, 0}, {Z[0] * A, Z[1] * A, Z[2] * A, away * A + B}, {Z[0], Z[1], Z[2], away}};
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) m[k * 4 + i] = row[i][k];
}
static void from_sun(float *m, const float *to, float size) {
    float Z[3] = {-to[0], -to[1], -to[2]}, l = sqrtf(Z[2] * Z[2] + Z[0] * Z[0]), X[3] = {Z[2] / l, 0, -Z[0] / l}, Y[3] = {Z[1] * X[2], Z[2] * X[0] - Z[0] * X[2], -Z[1] * X[0]};
    float row[4][4] = {{X[0] / size, X[1] / size, X[2] / size, 0}, {Y[0] / size, Y[1] / size, Y[2] / size, 0}, {Z[0] / 900, Z[1] / 900, Z[2] / 900, 0}, {0, 0, 0, 1}};
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) m[k * 4 + i] = row[i][k];
}
static void layers(const Layer *l, int n, const float *view, const float *sun, const float *eye, const float *mid, int shadow) {
    for (int k = n - 1; k >= 0; k--) {          /* von hinten nach vorn, wegen Durchscheinendem */
        if (shadow && l[k].flat) continue;
        use(l[k].flat ? wall : voxels);
        pUniformMatrix4fv(where("view"), 1, GL_FALSE, view); pUniformMatrix4fv(where("sunview"), 1, GL_FALSE, sun);
        pUniform3f(where("mid"), mid[0], mid[1], mid[2]); pUniform2f(where("lay"), l[k].z, (FAR_AWAY + l[k].z - mid[2]) / FAR_AWAY);
        pUniform1i(where("t"), 0); pUniform1i(where("h"), 1); pUniform1i(where("s"), 2);
        if (l[k].flat) { pUniform1f(where("tile"), l[k].tile); pDrawArrays(GL_TRIANGLE_STRIP, 0, 4); continue; }
        pUniform3f(where("eye"), eye[0], eye[1], eye[2]);
        pBindBuffer(GL_ARRAY_BUFFER, grid[2]); pVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, (void *)(l[k].first * 3 * sizeof(float)));
        pDrawElementsInstanced(GL_TRIANGLES, FACES * 6, GL_UNSIGNED_SHORT, 0, l[k].n);
    }
}
static void light_up(const float *to, const float *l, const float *lamp) {
    GLuint p[2] = {voxels, wall};
    for (int i = 0; i < 2; i++) {
        use(p[i]);
        pUniform3f(where("to"), to[0], to[1], to[2]); pUniform3f(where("sun"), l[2], l[3], l[4]); pUniform3f(where("sky"), l[5], l[6], l[7]);
        pUniform4f(where("lamp"), lamp[0], lamp[1], lamp[2], lamp[3]); pUniform1f(where("on"), light != LIGHT_OFF);
    }
}
void cube_picture(SDL_Renderer *r, const SDL_FRect *dst, int moved) {
    static const float gaps[CUBE_N] = {0, .45f, 1, 1.9f};
    static Layer l[8];
    static float z[8], middle, part = 1;
    static int n, had[8], flat[8], uploaded;
    int w, h, dw = (int)(dst->w + .5f), dh = (int)(dst->h + .5f);
    if (dw < 1 || dh < 1) return;
    camera();
    SDL_GetRendererOutputSize(r, &w, &h);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    SDL_RenderFlush(r);
    take();
    pBindVertexArray(vao);
    pActiveTexture(GL_TEXTURE0 + 2); pBindTexture(GL_TEXTURE_2D, shade);
    pActiveTexture(GL_TEXTURE0 + 1); pBindTexture(GL_TEXTURE_2D, heights);
    pActiveTexture(GL_TEXTURE0); pBindTexture(GL_TEXTURE_2D, colors);
    if (moved || !uploaded) {
        static float chunk[8 * MW * MH][3];
        int order[8], used = 0, total = 0, biggest = 0;
        uploaded = 1; n = 0;
        depth_watch();
        part = depth_fine();
        for (int p = 0; p < 4; p++) {           /* wie das GBA sie stapelt: erst die Figuren, dann Ebene 0 bis 3 */
            if (depth_used[4 + p]) order[used++] = 4 + p;
            for (int i = 0; i < 4; i++) if (depth_used[i] && depth_rank[i] == p) order[used++] = i;
        }
        float at = 0;
        int solid = 0;
        for (int k = 0; k < used; k++) {
            int i = order[k], have = shape(i), sum = have * 100 / (SCREEN_W * SCREEN_H);
            if (!have) { had[i] = 0; continue; }
            flat[i] = i < 4 && sum >= (flat[i] ? 90 : 97);
            pActiveTexture(GL_TEXTURE0); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, SCREEN_H * i, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, depth_px[i]);
            pActiveTexture(GL_TEXTURE0 + 1); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, SCREEN_H * i, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, form);
            if (i < 4 && solid++) at += 34 * gaps[cube];        /* zwischen den Ebenen ist Luft, Figuren stehen dicht davor */
            if (!had[i]) z[i] = at; else z[i] += (at - z[i]) * .15f;
            had[i] = 1;
            Layer *o = &l[n++];
            *o = (Layer){i, flat[i], total, 0, z[i]};
            if (i >= 4 && have > biggest) { biggest = have; if (fabsf(middle - z[i]) > 200) middle = z[i]; middle += (z[i] + 8 - middle) * .05f; }
            at += i < 4 ? flat[i] ? 1 : 19 : 13;
            if (!flat[i]) for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
                int any = 0;
                for (int b = 0; b < CELL; b++) for (int a = 0; a < CELL; a++) any |= form[y * CELL + b][x * CELL + a][2];
                if (any) { float v[3] = {i, x, y}; memcpy(chunk[total++], v, sizeof v); o->n++; }
            }
        }
        for (int i = 0; i < 8; i++) if (!depth_used[i]) had[i] = 0;
        pActiveTexture(GL_TEXTURE0); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, SCREEN_H * 8, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, depth_px[8]);
        pBindBuffer(GL_ARRAY_BUFFER, grid[2]); pBufferData(GL_ARRAY_BUFFER, total * sizeof *chunk, chunk, GL_STREAM_DRAW);
    }
    int rw = (int)(dw * part), rh = (int)(dh * part);
    if (made_w != dw || made_h != dh) {          /* Zwischenbild mit geglaetteten Kanten; kleiner gerechnet wird in seiner Ecke */
        made_w = dw; made_h = dh;
        pBindFramebuffer(GL_FRAMEBUFFER, ms_to);
        for (int i = 0; i < 2; i++) {
            pBindRenderbuffer(GL_RENDERBUFFER, ms[i]); pRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, i ? GL_DEPTH_COMPONENT24 : GL_RGBA8, dw, dh);
            pFramebufferRenderbuffer(GL_FRAMEBUFFER, i ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms[i]);
        }
        if (pCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "3D-Modus: kein Zwischenbild\n"); cube = cube_ready = 0; give_back(); return; }
    }
    static int pw, ph;
    if (pw != rw || ph != rh) {
        static GLuint old;
        pw = rw; ph = rh;
        pActiveTexture(GL_TEXTURE0);
        if (!old) old = plain = texture(rw, rh, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
        else { pBindTexture(GL_TEXTURE_2D, plain); pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0); }
        pBindFramebuffer(GL_FRAMEBUFFER, plain_to); pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, plain, 0);
        pBindTexture(GL_TEXTURE_2D, colors);
    }
    depth_rows = rh;
    float s[8], dark, hx, hy, to[3], view[16], sun[16], mid[3] = {SCREEN_W / 2, SCREEN_H / 2, middle}, lamp[4] = {0};
    depth_sun(s, &dark);
    depth_hero(&hx, &hy);
    if (light == LIGHT_LAMP) { s[0] = -4; s[1] = -6; s[2] = .10f; s[3] = .12f; s[4] = .22f; lamp[0] = hx - mid[0]; lamp[1] = mid[1] - hy + 26; lamp[2] = -34; lamp[3] = 1; }
    float len = sqrtf(s[0] * s[0] + s[1] * s[1] + 81);
    to[0] = s[0] / len; to[1] = -s[1] / len; to[2] = -9 / len;
    from_sun(sun, to, 330);
    float fy = FAR_AWAY / (SCREEN_H / 2.f), fx = fy * dh / dw, away = FAR_AWAY * zoom;
    look(view, yaw, pitch, away, fx, fy);
    float eye[3] = {sinf(yaw) * cosf(pitch) * away, sinf(pitch) * away, -cosf(yaw) * cosf(pitch) * away}, sunny[3] = {to[0] * 9000, to[1] * 9000, to[2] * 9000};
    light_up(to, s, lamp);
    pEnable(GL_DEPTH_TEST); pDepthFunc(GL_LEQUAL); pDepthMask(GL_TRUE);
    if (light != LIGHT_OFF) {                   /* was die Sonne sieht */
        pActiveTexture(GL_TEXTURE0 + 2); pBindTexture(GL_TEXTURE_2D, 0);
        pBindFramebuffer(GL_FRAMEBUFFER, shade_to); pViewport(0, 0, SHADOW, SHADOW); pClear(GL_DEPTH_BUFFER_BIT);
        layers(l, n, sun, sun, sunny, mid, 1);
        pBindTexture(GL_TEXTURE_2D, shade);
    }
    pBindFramebuffer(GL_FRAMEBUFFER, ms_to); pViewport(0, 0, rw, rh); pClear(GL_DEPTH_BUFFER_BIT);
    pDepthMask(GL_FALSE); pDisable(GL_DEPTH_TEST);
    use(backdrop); pUniform1i(where("t"), 0);
    if (light == LIGHT_OFF) pUniform3f(where("tint"), 1, 1, 1); else pUniform3f(where("tint"), s[5] + s[2] * .8f, s[6] + s[3] * .8f, s[7] + s[4] * .8f);
    pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    pDepthMask(GL_TRUE); pEnable(GL_DEPTH_TEST); pEnable(GL_BLEND); pBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    layers(l, n, view, sun, eye, mid, 0);
    pDisable(GL_BLEND); pDisable(GL_DEPTH_TEST);
    pBindFramebuffer(GL_READ_FRAMEBUFFER, ms_to); pBindFramebuffer(GL_DRAW_FRAMEBUFFER, plain_to);
    pBlitFramebuffer(0, 0, rw, rh, 0, 0, rw, rh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    pBindFramebuffer(GL_FRAMEBUFFER, was.frame);
    pActiveTexture(GL_TEXTURE0); pBindTexture(GL_TEXTURE_2D, plain);
    pViewport((int)dst->x, h - (int)dst->y - dh, dw, dh);
    use(stretch); pUniform1i(where("t"), 0); pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    give_back();
}
#endif

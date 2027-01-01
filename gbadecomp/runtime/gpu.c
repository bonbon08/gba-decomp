#define _GNU_SOURCE
#include "gpu.h"
typedef int gpu_nothing;
#ifdef HANDHELD
/* Der Prozessor sieht sich in 240 x 160 zu jedem Punkt die vier Nachbarn an und merkt sich im Alphakanal, welche seiner Ecken abgeschnitten
   werden (video.c, dieselbe Regel wie Scale2x). Der Grafikchip zeichnet in voller Aufloesung: die 16 Kombinationen von Ecken sind vorab in
   einen kleinen Atlas gerechnet, darin steht je Stelle, wie weit daneben die Farbe zu holen ist. Bruchteile mischt der lineare Filter, das ist
   die Glaettung. Gemessen auf dem GC860 bei 640 x 480: 7 ms. Groessere Tabellen und Rechnen im Shader sind beide langsamer, und
   die Ecken vom Chip suchen zu lassen kostet 2,7 ms, die er neben dem Spiel nicht hat. */
#include <SDL_opengles2.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <drm/etnaviv_drm.h>
#define GL_FUNCS(X) \
    X(void, ActiveTexture, (GLenum)) X(void, AttachShader, (GLuint, GLuint)) X(void, BindAttribLocation, (GLuint, GLuint, const char *)) X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BindTexture, (GLenum, GLuint)) X(void, BufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(void, CompileShader, (GLuint)) X(GLuint, CreateProgram, (void)) X(GLuint, CreateShader, (GLenum)) X(void, Disable, (GLenum)) X(void, DrawArrays, (GLenum, GLint, GLsizei)) \
    X(void, Enable, (GLenum)) X(void, EnableVertexAttribArray, (GLuint)) X(void, GenBuffers, (GLsizei, GLuint *)) \
    X(void, GenTextures, (GLsizei, GLuint *)) X(void, GetIntegerv, (GLenum, GLint *)) X(void, GetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) X(void, GetShaderiv, (GLuint, GLenum, GLint *)) X(GLint, GetUniformLocation, (GLuint, const char *)) X(GLboolean, IsEnabled, (GLenum)) \
    X(void, LinkProgram, (GLuint)) X(void, ShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, TexParameteri, (GLenum, GLenum, GLint)) X(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) X(void, Uniform1i, (GLint, GLint)) \
    X(void, UseProgram, (GLuint)) X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) X(void, Viewport, (GLint, GLint, GLsizei, GLsizei))
#define X(ret, name, args) static ret (*p##name) args;
GL_FUNCS(X)
#undef X
static int (*flush)(SDL_Renderer *);
int gpu_on;
static GLuint picture, codes, shapes, square, paint;
static int made_w, made_h;

static GLuint texture(GLint filter, int w, int h) {
    GLuint t;
    pGenTextures(1, &t);
    pBindTexture(GL_TEXTURE_2D, t);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); pTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (w) pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    return t;
}
static GLuint program(const char *vertex, const char *pixel) {
    GLuint p = pCreateProgram();
    GLint ok;
    for (int i = 0; i < 2; i++) {
        GLuint s = pCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        pShaderSource(s, 1, i ? &pixel : &vertex, 0);
        pCompileShader(s);
        pGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char why[500] = ""; pGetShaderInfoLog(s, sizeof why, 0, why); fprintf(stderr, "Shader: %s\n", why); return 0; }
        pAttachShader(p, s);
    }
    pBindAttribLocation(p, 0, "p");             /* 0 haelt auch SDL immer eingeschaltet */
    pLinkProgram(p);
    pGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) return 0;
    pUseProgram(p);
    pUniform1i(pGetUniformLocation(p, "t"), 0); pUniform1i(pGetUniformLocation(p, "k"), 1); pUniform1i(pGetUniformLocation(p, "a"), 2);
    return p;
}
/* glTexSubImage2D wartet, bis der Grafikchip mit dem vorigen Bild fertig ist, und sortiert dann Punkt fuer Punkt um: bis zu 6 ms je Bild.
   Hier kommt der Speicher vom Treiber (etnaviv), der Prozessor schreibt zeilenweise hinein und der Chip sortiert selbst um: 1,5 ms.
   Zwei Puffer im Wechsel; gueltig wird der neue Inhalt erst, wenn die Textur ihr Bild noch einmal zugewiesen bekommt */
enum { SHARED = 2 };
static struct { u32 handle, *px; void *image; GLuint tex, code; int from, to; } shared[SHARED];
static int card = -1, turn;
static void (*image_to_texture)(GLenum, void *);
static void shared_start(void) {
    void *egl = dlopen("libEGL.so.1", RTLD_LAZY);
    void *(*display)(void) = egl ? dlsym(egl, "eglGetCurrentDisplay") : 0;
    void *(*create)(void *, void *, unsigned, void *, const int *) = SDL_GL_GetProcAddress("eglCreateImageKHR");
    image_to_texture = SDL_GL_GetProcAddress("glEGLImageTargetTexture2DOES");
    if (!display || !create || !image_to_texture || getenv("GPU_COPY")) return;
    int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC), size = SCREEN_W * SCREEN_H * 4;
    for (int i = 0; fd >= 0 && i < SHARED; i++) {
        struct drm_etnaviv_gem_new want = {.size = size, .flags = ETNA_BO_CACHED};
        if (ioctl(fd, DRM_IOCTL_ETNAVIV_GEM_NEW, &want)) { close(fd); return; }
        struct drm_etnaviv_gem_info info = {.handle = want.handle};
        struct drm_prime_handle out = {.handle = want.handle, .flags = DRM_CLOEXEC | DRM_RDWR};
        if (ioctl(fd, DRM_IOCTL_ETNAVIV_GEM_INFO, &info) || ioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &out)) { close(fd); return; }
        void *px = mmap64(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, info.offset);
        const int about[] = {0x3057, SCREEN_W, 0x3056, SCREEN_H, 0x3271, 0x34324241 /* AB24 */, 0x3272, out.fd, 0x3273, 0, 0x3274, SCREEN_W * 4, 0x3038};   /* Breite, Hoehe, Format, Datei, Anfang, Zeilenlaenge, Ende */
        void *image = px == MAP_FAILED ? 0 : create(display(), 0, 0x3270 /* EGL_LINUX_DMA_BUF_EXT */, 0, about);
        close(out.fd);
        if (!image) { close(fd); return; }
        shared[i].handle = want.handle; shared[i].px = px; shared[i].image = image; shared[i].tex = texture(GL_LINEAR, 0, 0); shared[i].code = texture(GL_NEAREST, 0, 0);
        shared[i].from = 0; shared[i].to = SCREEN_H;
    }
    card = fd;
}
static void shared_picture(const u32 *px, int from, int to) {
    for (int i = 0; i < SHARED; i++) { if (from < shared[i].from) shared[i].from = from; if (to > shared[i].to) shared[i].to = to; }
    turn = (turn + 1) % SHARED;
    from = shared[turn].from; to = shared[turn].to;
    struct drm_etnaviv_gem_cpu_prep start = {.handle = shared[turn].handle, .op = ETNA_PREP_WRITE};
    struct drm_etnaviv_gem_cpu_fini end = {.handle = shared[turn].handle};
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    start.timeout.tv_sec = t.tv_sec + 1; start.timeout.tv_nsec = t.tv_nsec;
    ioctl(card, DRM_IOCTL_ETNAVIV_GEM_CPU_PREP, &start);
    memcpy(shared[turn].px + from * SCREEN_W, px + from * SCREEN_W, (size_t)(to - from) * SCREEN_W * 4);
    ioctl(card, DRM_IOCTL_ETNAVIV_GEM_CPU_FINI, &end);
    shared[turn].from = SCREEN_H; shared[turn].to = 0;
    picture = shared[turn].tex; codes = shared[turn].code;              /* dasselbe Bild mit zwei Filtern */
    pBindTexture(GL_TEXTURE_2D, codes); image_to_texture(GL_TEXTURE_2D, shared[turn].image);
    pBindTexture(GL_TEXTURE_2D, picture); image_to_texture(GL_TEXTURE_2D, shared[turn].image);
}
/* SDL merkt sich, was es eingestellt hat, und stellt es nicht noch einmal ein: alles wieder so hinterlassen */
static struct { GLint program, unit, tex, buffer, view[4]; int blend, scissor; } was;
static void take(void) {
    pGetIntegerv(GL_CURRENT_PROGRAM, &was.program); pGetIntegerv(GL_ACTIVE_TEXTURE, &was.unit); pGetIntegerv(GL_ARRAY_BUFFER_BINDING, &was.buffer);
    pGetIntegerv(GL_VIEWPORT, was.view);
    pActiveTexture(GL_TEXTURE0);
    pGetIntegerv(GL_TEXTURE_BINDING_2D, &was.tex);
    was.blend = pIsEnabled(GL_BLEND); was.scissor = pIsEnabled(GL_SCISSOR_TEST);
    pDisable(GL_BLEND); pDisable(GL_SCISSOR_TEST);
}
static void give_back(void) {
    pActiveTexture(GL_TEXTURE0); pBindTexture(GL_TEXTURE_2D, was.tex); pActiveTexture(was.unit);
    pBindBuffer(GL_ARRAY_BUFFER, was.buffer);
    pViewport(was.view[0], was.view[1], was.view[2], was.view[3]);
    if (was.blend) pEnable(GL_BLEND);
    if (was.scissor) pEnable(GL_SCISSOR_TEST);
    pUseProgram(was.program);
}
int gpu_start(SDL_Renderer *r) {
    static const float corner[] = {0, 0, 1, 0, 0, 1, 1, 1};
    SDL_RendererInfo about;
    flush = (int (*)(SDL_Renderer *))dlsym(RTLD_DEFAULT, "SDL_RenderFlush");      /* fehlt vor SDL 2.0.10 */
    if (!flush || SDL_GetRendererInfo(r, &about) || strcmp(about.name, "opengles2")) return 0;
#define X(ret, name, args) if (!(p##name = (ret (*) args)SDL_GL_GetProcAddress("gl" #name))) return 0;
    GL_FUNCS(X)
#undef X
    flush(r);
    take();
    picture = texture(GL_LINEAR, SCREEN_W, SCREEN_H);
    codes = texture(GL_NEAREST, SCREEN_W, SCREEN_H);
    shapes = texture(GL_NEAREST, 0, 0);
    pGenBuffers(1, &square);
    pBindBuffer(GL_ARRAY_BUFFER, square);
    pBufferData(GL_ARRAY_BUFFER, sizeof corner, corner, GL_STATIC_DRAW);
    paint = program("attribute vec2 p; varying vec2 v; void main() { v = p; gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0); }",
        "precision highp float; varying vec2 v; uniform sampler2D t, k, a;"
        "void main() {"
        " vec2 f = fract(v * vec2(240.0, 160.0)); f.y = f.y * (1.0 / 16.0) + texture2D(k, v).a * (255.0 / 256.0);"
        " gl_FragColor = texture2D(t, v + texture2D(a, f).xy * vec2(4.0 / 240.0, 4.0 / 160.0) - vec2(2.0 / 240.0, 2.0 / 160.0)); }");
    shared_start();
    give_back();
    made_w = 0;
    return gpu_on = paint != 0;
}
/* So viele verschiedene Lagen eines Bildschirmpunkts im Punkt des Spiels gibt es: 640 / 240 ergibt 8. Ist es nicht glatt, tun es 32 fast genau */
static int steps(int out, int in) {
    int a = out, b = in;
    while (b) { int t = a % b; a = b; b = t; }
    return out / a <= 16 && in / a % 2 ? out / a : 32;
}
static double at_most(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static void make_shapes(int w, int h) {
    static u8 px[16 * 32 * 32][4];
    int nx = steps(w, SCREEN_W), ny = steps(h, SCREEN_H);
    double rx = (double)w / SCREEN_W, ry = (double)h / SCREEN_H, sharp = (rx + ry) / 2 / 1.4142;
    for (int c = 0, i = 0; c < 16; c++) for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++, i++) {
        double ox = (x + 0.5) / nx - 0.5, oy = (y + 0.5) / ny - 0.5, ax = fabs(ox), ay = fabs(oy);
        double cut = c >> ((ox > 0) | (oy > 0) << 1) & 1 ? at_most((ax + ay - 0.5) * sharp + 0.5, 0, 1) : 0;       /* Anteil jenseits der Schnittkante */
        double fx = copysign(at_most((ax - 0.5) * rx + 0.5, 0, 0.5), ox), fy = copysign(at_most((ay - 0.5) * ry + 0.5, 0, 0.5), oy);  /* Kanten zwischen Punkten: ein Bildschirmpunkt breit */
        fx = copysign(cut, ox) + (1 - cut) * fx; fy *= 1 - cut;
        px[i][0] = lrint((fx - ox + 2) / 4 * 255); px[i][1] = lrint((fy - oy + 2) / 4 * 255);
        px[i][2] = 0; px[i][3] = 255;
    }
    pActiveTexture(GL_TEXTURE0);
    pBindTexture(GL_TEXTURE_2D, shapes);
    pTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, nx, ny * 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    made_w = w; made_h = h;
}
static void bind(int unit, GLuint t) { pActiveTexture(GL_TEXTURE0 + unit); pBindTexture(GL_TEXTURE_2D, t); }
void gpu_picture(SDL_Renderer *r, const u32 *px, int from, int to, const SDL_FRect *dst) {
    int w, h, x = (int)dst->x, y = (int)dst->y, dw = (int)(dst->w + 0.5f), dh = (int)(dst->h + 0.5f);
    SDL_GetRendererOutputSize(r, &w, &h);
    flush(r);
    take();
    if (made_w != dw || made_h != dh) make_shapes(dw, dh);
    pBindBuffer(GL_ARRAY_BUFFER, square);
    pEnableVertexAttribArray(0);
    pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    bind(1, 0); bind(0, picture);
    if (to > from) {
        if (card >= 0) shared_picture(px, from, to);
        else for (int i = 0; i < 2; i++) { pBindTexture(GL_TEXTURE_2D, i ? codes : picture); pTexSubImage2D(GL_TEXTURE_2D, 0, 0, from, SCREEN_W, to - from, GL_RGBA, GL_UNSIGNED_BYTE, px + (size_t)from * SCREEN_W); }
    }
    if (dw < w || dh < h) { SDL_SetRenderDrawColor(r, 0, 0, 0, 255); give_back(); SDL_RenderClear(r); flush(r); take(); pBindBuffer(GL_ARRAY_BUFFER, square); pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0); }
    bind(2, shapes); bind(1, codes); bind(0, picture);
    pViewport(x, h - y - dh, dw, dh);
    pUseProgram(paint);
    pDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    give_back();
}
/* SDL wartet beim Zeigen erst den vorigen Bildwechsel ab und schickt dann erst die Arbeit los; der Chip haette nur den Rest eines Bildes.
   So rechnet er schon waehrend des Wartens */
void gpu_flush(SDL_Renderer *r) {
    static void (*send)(void);
    if (!gpu_on) return;
    if (!send) send = SDL_GL_GetProcAddress("glFlush");
    if (send) { flush(r); send(); }
}
#endif

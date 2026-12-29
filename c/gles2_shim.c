// Linux ES2 / Wayland-EGL and FreeType ABIs. Each backend loads independently
// so text measurement and software-only self-tests need no EGL installation.
#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64
#include <math.h>
#include <time.h>
#define GL_BGRA_EXT 0x80E1
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <dlfcn.h>

#define PTR(h) ((void *)(uintptr_t)(h))
#define HANDLE(p) ((uint64_t)(uintptr_t)(p))

// Resolve into a temporary table. Never expose a partially loaded library.
#define RESOLVE(lib, member, symbol) do { \
    void *address = dlsym((lib), (symbol)); \
    if (!address) goto fail; \
    _Static_assert(sizeof(member) == sizeof(address), "dlsym pointer size"); \
    memcpy(&(member), &address, sizeof(address)); \
} while (0)

typedef struct { float x, y, r, g, b, a; } OpaqueVert;
typedef struct {
    float x, y, w, h, radius, border_w, softness, pad;
    float fr, fg, fb, fa, br, bg, bb, ba;
} RoundedQuad;
typedef struct { float x, y, w, h, u0, v0, u1, v1, r, g, b, a; } GlyphQuad;
typedef struct {
    float x, y, w, h, u0, v0, u1, v1, r, g, b, a, radius, softness, pad0, pad1;
} RgbaQuad;
_Static_assert(sizeof(RgbaQuad) == 64, "RGBA quad ABI");
typedef struct { float x, y, w, h, tr, tg, tb, ta, br, bg, bb, ba; } GradientQuad;
typedef struct {
    uint32_t width, height;
    int32_t left, top;
    float advance, ascender, line_height;
} FtMetrics;

_Static_assert(sizeof(OpaqueVert) == 24 && sizeof(RoundedQuad) == 64 &&
               sizeof(GlyphQuad) == 48 && sizeof(GradientQuad) == 48 &&
               sizeof(FtMetrics) == 28, "Blood renderer ABI");

enum {
    EGL_ALPHA_SIZE = 0x3021, EGL_BLUE_SIZE = 0x3022, EGL_GREEN_SIZE = 0x3023,
    EGL_RED_SIZE = 0x3024, EGL_DEPTH_SIZE = 0x3025, EGL_STENCIL_SIZE = 0x3026,
    EGL_NATIVE_VISUAL_ID = 0x302E, XR24 = 0x34325258, AR24 = 0x34325241,
    EGL_SURFACE_TYPE = 0x3033, EGL_NONE = 0x3038, EGL_RENDERABLE_TYPE = 0x3040,
    EGL_WINDOW_BIT = 4, EGL_OPENGL_ES2_BIT = 4, EGL_OPENGL_ES_API = 0x30A0,
    EGL_CONTEXT_CLIENT_VERSION = 0x3098, EGL_PLATFORM_WAYLAND_KHR = 0x31D8,
    GL_ONE = 1, GL_TRIANGLES = 4, GL_ONE_MINUS_SRC_ALPHA = 0x0303,
    GL_CULL_FACE = 0x0B44, GL_DEPTH_TEST = 0x0B71, GL_BLEND = 0x0BE2,
    GL_SCISSOR_TEST = 0x0C11, GL_UNPACK_ALIGNMENT = 0x0CF5, GL_TEXTURE_2D = 0x0DE1,
    GL_UNSIGNED_BYTE = 0x1401, GL_UNSIGNED_SHORT = 0x1403, GL_FLOAT = 0x1406,
    GL_RGBA = 0x1908, GL_RED_EXT = 0x1903, GL_LUMINANCE = 0x1909, GL_RENDERER = 0x1F01,
    GL_EXTENSIONS = 0x1F03, GL_LINEAR = 0x2601, GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803,
    GL_COLOR_BUFFER_BIT = 0x4000, GL_CLAMP_TO_EDGE = 0x812F, GL_TEXTURE0 = 0x84C0,
    GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STREAM_DRAW = 0x88E0,
    GL_STATIC_DRAW = 0x88E4, GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31,
    GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82
};

typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef unsigned int EGLBoolean;
typedef unsigned char GLboolean;
typedef void (*Proc)(void);
typedef void *(*PlatformDisplay)(unsigned int, void *, const int *);
typedef EGLBoolean (*SwapDamage)(void *, void *, const int *, int);

// Keep declarations and symbol names together to avoid drift.
#define RENDER_SYMBOLS(X) \
    X(wayland, void *, wl_egl_window_create, (void *, int, int)) \
    X(wayland, void, wl_egl_window_resize, (void *, int, int, int, int)) \
    X(wayland, void, wl_egl_window_destroy, (void *)) \
    X(egl, Proc, eglGetProcAddress, (const char *)) \
    X(egl, void *, eglGetDisplay, (void *)) \
    X(egl, EGLBoolean, eglInitialize, (void *, int *, int *)) \
    X(egl, EGLBoolean, eglTerminate, (void *)) \
    X(egl, const char *, eglQueryString, (void *, int)) \
    X(egl, EGLBoolean, eglBindAPI, (unsigned int)) \
    X(egl, EGLBoolean, eglChooseConfig, (void *, const int *, void **, int, int *)) \
    X(egl, EGLBoolean, eglGetConfigAttrib, (void *, void *, int, int *)) \
    X(egl, void *, eglCreateContext, (void *, void *, void *, const int *)) \
    X(egl, void *, eglCreateWindowSurface, (void *, void *, void *, const int *)) \
    X(egl, EGLBoolean, eglMakeCurrent, (void *, void *, void *, void *)) \
    X(egl, EGLBoolean, eglSwapInterval, (void *, int)) \
    X(egl, EGLBoolean, eglSwapBuffers, (void *, void *)) \
    X(egl, EGLBoolean, eglDestroyContext, (void *, void *)) \
    X(egl, EGLBoolean, eglDestroySurface, (void *, void *)) \
    X(gles, const uint8_t *, glGetString, (GLenum)) \
    X(gles, GLenum, glGetError, (void)) \
    X(gles, void, glScissor, (int, int, int, int)) \
    X(gles, void, glViewport, (int, int, int, int)) \
    X(gles, void, glEnable, (GLenum)) \
    X(gles, void, glDisable, (GLenum)) \
    X(gles, void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(gles, void, glClearColor, (float, float, float, float)) \
    X(gles, void, glClear, (unsigned int)) \
    X(gles, void, glBlendFunc, (GLenum, GLenum)) \
    X(gles, void, glGenBuffers, (int, GLuint *)) \
    X(gles, void, glDeleteBuffers, (int, const GLuint *)) \
    X(gles, void, glBindBuffer, (GLenum, GLuint)) \
    X(gles, void, glBufferData, (GLenum, ptrdiff_t, const void *, GLenum)) \
    X(gles, GLuint, glCreateShader, (GLenum)) \
    X(gles, void, glShaderSource, (GLuint, int, const char *const *, const int *)) \
    X(gles, void, glCompileShader, (GLuint)) \
    X(gles, void, glGetShaderiv, (GLuint, GLenum, int *)) \
    X(gles, void, glGetShaderInfoLog, (GLuint, int, int *, char *)) \
    X(gles, void, glDeleteShader, (GLuint)) \
    X(gles, GLuint, glCreateProgram, (void)) \
    X(gles, void, glAttachShader, (GLuint, GLuint)) \
    X(gles, void, glBindAttribLocation, (GLuint, GLuint, const char *)) \
    X(gles, void, glLinkProgram, (GLuint)) \
    X(gles, void, glGetProgramiv, (GLuint, GLenum, int *)) \
    X(gles, void, glGetProgramInfoLog, (GLuint, int, int *, char *)) \
    X(gles, void, glDeleteProgram, (GLuint)) \
    X(gles, void, glUseProgram, (GLuint)) \
    X(gles, int, glGetUniformLocation, (GLuint, const char *)) \
    X(gles, void, glUniform2f, (int, float, float)) \
    X(gles, void, glUniform1f, (int, float)) \
    X(gles, void, glUniform4f, (int, float, float, float, float)) \
    X(gles, void, glUniform1i, (int, int)) \
    X(gles, void, glEnableVertexAttribArray, (GLuint)) \
    X(gles, void, glDisableVertexAttribArray, (GLuint)) \
    X(gles, void, glVertexAttribPointer, (GLuint, int, GLenum, GLboolean, int, const void *)) \
    X(gles, void, glDrawElements, (GLenum, int, GLenum, const void *)) \
    X(gles, void, glActiveTexture, (GLenum)) \
    X(gles, void, glGenTextures, (int, GLuint *)) \
    X(gles, void, glDeleteTextures, (int, const GLuint *)) \
    X(gles, void, glBindTexture, (GLenum, GLuint)) \
    X(gles, void, glPixelStorei, (GLenum, int)) \
    X(gles, void, glTexParameteri, (GLenum, GLenum, int)) \
    X(gles, void, glTexImage2D, (GLenum, int, int, int, int, int, GLenum, GLenum, const void *)) \
    X(gles, void, glTexSubImage2D, (GLenum, int, int, int, int, int, GLenum, GLenum, const void *))

typedef struct {
    void *wayland, *egl, *gles;
    PlatformDisplay eglGetPlatformDisplayEXT;
#define DECLARE(lib, result, name, params) result (*name) params;
    RENDER_SYMBOLS(DECLARE)
#undef DECLARE
} Graphics;
static Graphics gl;

void omarchy_gl_configure_egl_buffers(void)
{
    const char *override = getenv("OMARCHY_SHELL_EGL_MAX_BUFFERS");
    setenv("egl_wayland_max_buffers", override && *override ? override : "2", 1);
}

static int load_graphics(void)
{
    if (gl.egl) return 1;
    omarchy_gl_configure_egl_buffers();
    Graphics api = {0};
    api.wayland = dlopen("libwayland-egl.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!api.wayland) goto fail;
    api.egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!api.egl) goto fail;
    api.gles = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!api.gles) goto fail;
#define LOAD(lib, result, name, params) RESOLVE(api.lib, api.name, #name);
    RENDER_SYMBOLS(LOAD)
#undef LOAD
    Proc platform = api.eglGetProcAddress("eglGetPlatformDisplayEXT");
    memcpy(&api.eglGetPlatformDisplayEXT, &platform, sizeof(platform));
    if (!api.eglGetPlatformDisplayEXT) {
        void *sym = dlsym(api.egl, "eglGetPlatformDisplayEXT");
        memcpy(&api.eglGetPlatformDisplayEXT, &sym, sizeof(sym));
    }
    gl = api;
    return 1;
fail:
    if (api.gles) dlclose(api.gles);
    if (api.egl) dlclose(api.egl);
    if (api.wayland) dlclose(api.wayland);
    return 0;
}

enum { OPAQUE, ROUNDED, GLYPH, GRADIENT, TEXTURED_RGBA, TEXTURED_WALL, TEXTURED_FLAT,
       ROUNDED_FILL, PROGRAM_COUNT, FLAT_BLEND };
enum { RING_SIZE = 3, MAX_QUADS = 4096 };
typedef struct {
    GLuint id;
    int projection, sampler;
    uint64_t generation;
    int offset, scale, alpha;
} Program;
typedef struct {
    int enabled, x, y, w, h;
} Clip;
typedef struct {
    int type, stride, count;
    size_t vertex_offset, index_offset;
    float pw, ph;
    Clip clip;
} Draw;
typedef struct {
    void *config, *context;
    GLenum format;
    GLuint quad_ebo, ring_vbo[RING_SIZE], ring_ibo[RING_SIZE];
    unsigned ring_idx;
    GLuint atlas, rgba_atlas;
    GLuint wall_tex;
    uint32_t wall_w, wall_h;
    uint64_t wall_rev;
    uint32_t atlas_w, atlas_h, rgba_w, rgba_h;
    uint64_t atlas_gen, atlas_rev, rgba_gen, rgba_rev;
    Program programs[PROGRAM_COUNT];
    uint8_t *vbuf, *ibuf;
    Draw *draws;
    size_t vcap, icap, dcap, vbytes, ibytes, count;
    int ready, software, has_bgra;
} Shared;
typedef struct Display {
    uint64_t wl;
    void *egl;
    SwapDamage damage;
    Shared classes[2];
    struct Display *next;
} Display;
typedef struct {
    Display *display;
    Shared *shared;
    void *wl_surface;
    void *window, *surface;
    int transparent, failed;
    Clip clip;
    // Immutable between captures. Geometry lives in dedicated GPU buffers,
    // independent of all other windows sharing the streaming ring.
    GLuint buffers[2];
    Draw *cached;
    size_t capacity, count;
    uint64_t generation;
} Window;
typedef struct {
    float dx, dy, scale, alpha;
    Clip outer;
} Pose;

static Display *displays;
static Window *current;
static int debug_errors;
void omarchy_gl_set_debug_errors(int32_t enable) { debug_errors = enable != 0; }

static char *sources[PROGRAM_COUNT * 2];
static uint64_t generation;

static void free_sources(void)
{
    for (size_t i = 0; i < PROGRAM_COUNT * 2; ++i) {
        free(sources[i]);
        sources[i] = NULL;
    }
}

static char *copy_string(const uint8_t *s, size_t n)
{
    if (!s || !n || n == SIZE_MAX || memchr(s, 0, n)) return NULL;
    char *copy = malloc(n + 1);
    if (copy) {
        memcpy(copy, s, n);
        copy[n] = '\0';
    }
    return copy;
}

void omarchy_gl_set_shaders(const uint8_t *ovs, size_t ovn, const uint8_t *ofs, size_t ofn,
                            const uint8_t *rvs, size_t rvn, const uint8_t *rfs, size_t rfn,
                            const uint8_t *gvs, size_t gvn, const uint8_t *gfs, size_t gfn,
                            const uint8_t *lvs, size_t lvn, const uint8_t *lfs, size_t lfn)
{
    const uint8_t *input[] = { ovs, ofs, rvs, rfs, gvs, gfs, lvs, lfs };
    size_t lengths[] = { ovn, ofn, rvn, rfn, gvn, gfn, lvn, lfn };
    char *copies[8] = {0};
    for (size_t i = 0; i < 8; ++i) {
        copies[i] = copy_string(input[i], lengths[i]);
        if (!copies[i]) goto fail;
    }
    if (!generation && atexit(free_sources) != 0) goto fail;
    for (size_t i = 0; i < 8; ++i) free(sources[i]);
    memcpy(sources, copies, sizeof(copies));
    ++generation;
    return;
fail:
    for (size_t i = 0; i < 8; ++i) free(copies[i]);
}

uint64_t omarchy_gl_shader_generation(void) { return generation; }

void omarchy_gl_set_variant(uint32_t variant, const uint8_t *vs, size_t vn, const uint8_t *fs, size_t fn)
{
    if (variant >= PROGRAM_COUNT - TEXTURED_RGBA) return;
    unsigned type = TEXTURED_RGBA + variant;
    char *v = copy_string(vs, vn), *f = copy_string(fs, fn);
    if (!v || !f || (!generation && atexit(free_sources))) {
        free(v);
        free(f);
        return;
    }
    free(sources[2 * type]);
    free(sources[2 * type + 1]);
    sources[2 * type] = v;
    sources[2 * type + 1] = f;
    ++generation;
}

static int has_extension(const char *list, const char *name)
{
    if (!list) return 0;
    size_t n = strlen(name);
    for (const char *s = list; (s = strstr(s, name)) != NULL; s += n) {
        if ((s == list || s[-1] == ' ') && (s[n] == ' ' || !s[n])) return 1;
    }
    return 0;
}

static void *choose_config(void *display, int alpha)
{
    const int attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, alpha,
        EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
    };
    int count = 0;
    if (!gl.eglChooseConfig(display, attrs, NULL, 0, &count) || count < 1) return NULL;
    void **configs = calloc((size_t)count, sizeof(*configs));
    if (!configs) return NULL;
    void *match = NULL;
    int found = 0;
    if (gl.eglChooseConfig(display, attrs, configs, count, &found)) {
        for (int i = 0; i < found && i < count; ++i) {
            int exact = configs[i] != NULL;
            // eglChooseConfig treats component sizes as minima.
            for (int j = 4; exact && attrs[j] != EGL_NONE; j += 2) {
                int bits;
                exact = gl.eglGetConfigAttrib(display, configs[i], attrs[j], &bits)
                        && bits == attrs[j + 1];
            }
            if (!exact) continue;
            int visual = 0;
            if (gl.eglGetConfigAttrib(display, configs[i], EGL_NATIVE_VISUAL_ID, &visual)
                && visual == (alpha ? AR24 : XR24)) {
                match = configs[i];
                break;
            }
            // Some EGL implementations don't publish a native visual ID.
            if (!visual && !match) match = configs[i];
        }
    }
    free(configs);
    return match;
}

static Display *get_display(uint64_t wl)
{
    for (Display *d = displays; d; d = d->next)
        if (d->wl == wl) return d;
    Display *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->wl = wl;
    if (gl.eglGetPlatformDisplayEXT)
        d->egl = gl.eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_KHR, PTR(wl), NULL);
    if (!d->egl) d->egl = gl.eglGetDisplay(PTR(wl));
    if (!d->egl || !gl.eglBindAPI(EGL_OPENGL_ES_API) || !gl.eglInitialize(d->egl, NULL, NULL)) {
        free(d);
        return NULL;
    }
    const char *ext = gl.eglQueryString(d->egl, 0x3055); // EGL_EXTENSIONS
    Proc proc = NULL;
    if (has_extension(ext, "EGL_KHR_swap_buffers_with_damage"))
        proc = gl.eglGetProcAddress("eglSwapBuffersWithDamageKHR");
    if (!proc && has_extension(ext, "EGL_EXT_swap_buffers_with_damage"))
        proc = gl.eglGetProcAddress("eglSwapBuffersWithDamageEXT");
    memcpy(&d->damage, &proc, sizeof(proc));
    d->next = displays;
    displays = d;
    return d;
}

static int make_current(Window *w)
{
    if (current == w) return 1;
    if (!w->surface || !gl.eglMakeCurrent(w->display->egl, w->surface, w->surface,
                                          w->shared->context)) return 0;
    current = w;
    return 1;
}

void omarchy_gl_unbind_window(uint64_t win)
{
    Window *w = PTR(win);
    if (w && current == w && gl.eglMakeCurrent(w->display->egl, NULL, NULL, NULL))
        current = NULL;
}

static void release_snapshot(Window *w)
{
    if (w->buffers[0] && make_current(w)) gl.glDeleteBuffers(2, w->buffers);
    memset(w->buffers, 0, sizeof(w->buffers));
    free(w->cached);
    w->cached = NULL;
    w->capacity = w->count = 0;
}

static int drop_swapchain(Window *w)
{
    release_snapshot(w);
    int ok = 1;
    if (current == w) {
        ok = gl.eglMakeCurrent(w->display->egl, NULL, NULL, NULL);
        current = NULL;
    }
    if (w->surface && !gl.eglDestroySurface(w->display->egl, w->surface)) ok = 0;
    w->surface = NULL;
    if (w->window) gl.wl_egl_window_destroy(w->window);
    w->window = NULL;
    return ok;
}

static int create_swapchain(Window *w, uint32_t width, uint32_t height)
{
    w->window = gl.wl_egl_window_create(w->wl_surface, (int)width, (int)height);
    if (!w->window) return 0;
    w->surface = gl.eglCreateWindowSurface(w->display->egl, w->shared->config, w->window, NULL);
    if (!make_current(w)) return 0;
    return gl.eglSwapInterval(w->display->egl, 0);
}

void omarchy_gl_destroy_window(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    drop_swapchain(w);
    free(w);
}

static void delete_buffers(Shared *s)
{
    gl.glDeleteBuffers(1, &s->quad_ebo);
    gl.glDeleteBuffers(RING_SIZE, s->ring_vbo);
    gl.glDeleteBuffers(RING_SIZE, s->ring_ibo);
}

// All surfaces have gone by now. On EGL without surfaceless contexts
// destroying the last context releases the entire share group implicitly.
void omarchy_gl_release_display(uint64_t wl)
{
    Display **link = &displays;
    while (*link && (*link)->wl != wl) link = &(*link)->next;
    Display *d = *link;
    if (!d) return;
    *link = d->next;
    for (int i = 0; i < 2; ++i) {
        Shared *s = &d->classes[i];
        if (!s->context) continue;
        if (gl.eglMakeCurrent(d->egl, NULL, NULL, s->context)) {
            current = NULL;
            gl.glUseProgram(0);
            for (int j = 0; j < PROGRAM_COUNT; ++j)
                if (s->programs[j].id) gl.glDeleteProgram(s->programs[j].id);
            delete_buffers(s);
            gl.glDeleteTextures(1, &s->atlas);
            gl.glDeleteTextures(1, &s->rgba_atlas);
            gl.glDeleteTextures(1, &s->wall_tex);
            gl.eglMakeCurrent(d->egl, NULL, NULL, NULL);
        }
        gl.eglDestroyContext(d->egl, s->context);
        free(s->vbuf);
        free(s->ibuf);
        free(s->draws);
    }
    gl.eglTerminate(d->egl);
    free(d);
}

static int create_buffers(Shared *s)
{
    gl.glGenBuffers(1, &s->quad_ebo);
    gl.glGenBuffers(RING_SIZE, s->ring_vbo);
    gl.glGenBuffers(RING_SIZE, s->ring_ibo);
    if (!s->quad_ebo) return 0;
    for (int i = 0; i < RING_SIZE; ++i)
        if (!s->ring_vbo[i] || !s->ring_ibo[i]) return 0;
    size_t bytes = MAX_QUADS * 6 * sizeof(uint16_t);
    uint16_t *indices = malloc(bytes);
    if (!indices) return 0;
    for (unsigned i = 0; i < MAX_QUADS; ++i) {
        uint16_t *p = indices + 6 * i;
        p[0] = p[3] = (uint16_t)(4 * i);
        p[1] = (uint16_t)(4 * i + 1);
        p[2] = p[4] = (uint16_t)(4 * i + 2);
        p[5] = (uint16_t)(4 * i + 3);
    }
    gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->quad_ebo);
    gl.glBufferData(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)bytes, indices, GL_STATIC_DRAW);
    free(indices);
    return !debug_errors || gl.glGetError() == 0;
}

static int valid_size(uint32_t width, uint32_t height)
{
    return width && height && width <= INT32_MAX && height <= INT32_MAX;
}

uint64_t omarchy_gl_create_window(uint64_t display, uint64_t surface, uint32_t width,
                                  uint32_t height, int32_t transparent, int32_t allow_software,
                                  int32_t strict_opaque)
{
    if (!display || !surface || !valid_size(width, height) || !load_graphics()) return 0;
    Window *w = calloc(1, sizeof(*w));
    if (!w) return 0;
    w->transparent = transparent;
    Display *d = w->display = get_display(display);
    if (!d) goto fail;
    int alpha = !!transparent;
    Shared *s = &d->classes[alpha];
    if (!s->config) s->config = choose_config(d->egl, alpha * 8);
    if (!s->config && !strict_opaque) {
        alpha ^= 1;
        s = &d->classes[alpha];
        if (!s->config) s->config = choose_config(d->egl, alpha * 8);
    }
    if (!s->config) goto fail;
    if (!s->context) {
        const int attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        void *sibling = d->classes[1 - alpha].context;
        if (sibling) s->context = gl.eglCreateContext(d->egl, s->config, sibling, attrs);
        if (!s->context) s->context = gl.eglCreateContext(d->egl, s->config, NULL, attrs);
        if (!s->context) goto fail;
    }
    w->shared = s;
    w->wl_surface = PTR(surface);
    if (!create_swapchain(w, width, height)) goto fail;
    if (!s->ready) {
        const char *renderer = (const char *)gl.glGetString(GL_RENDERER);
        if (!renderer) goto fail;
        s->software = strcasestr(renderer, "llvmpipe") || strcasestr(renderer, "softpipe")
                      || strcasestr(renderer, "swrast");
        const char *ext = (const char *)gl.glGetString(GL_EXTENSIONS);
        s->has_bgra = has_extension(ext, "GL_EXT_texture_format_BGRA8888") ||
                      has_extension(ext, "GL_IMG_texture_format_BGRA8888");
        s->format = has_extension(ext, "GL_EXT_texture_rg") ||
                    has_extension(ext, "GL_ARB_texture_rg") ? GL_RED_EXT : GL_LUMINANCE;
        if (!create_buffers(s)) {
            delete_buffers(s);
            goto fail;
        }
        gl.glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        s->ready = 1;
    }
    if (s->software && !allow_software) goto fail;
    return HANDLE(w);
fail:
    omarchy_gl_destroy_window(HANDLE(w));
    return 0;
}

int32_t omarchy_gl_resize_window(uint64_t win, uint32_t width, uint32_t height)
{
    Window *w = PTR(win);
    if (!w || !valid_size(width, height)) return 0;
    if (!w->wl_surface) {
        gl.wl_egl_window_resize(w->window, (int)width, (int)height, 0, 0);
        return 1;
    }
    // A delayed wl_buffer.release can strand old Mesa images on an idle surface.
    // Retire the entire swapchain, keeping the role, context and GPU assets.
    return w->display && w->shared && w->surface && drop_swapchain(w) &&
           create_swapchain(w, width, height);
}

typedef struct {
    const char *name;
    int width;
} Attribute;
static const Attribute layouts[PROGRAM_COUNT][5] = {
    [OPAQUE] = { { "a_pos", 2 }, { "a_fill", 4 } },
    [ROUNDED] = { { "a_pos", 2 }, { "a_local_half", 4 }, { "a_fill", 4 },
                  { "a_border", 4 }, { "a_params", 4 } },
    [GLYPH] = { { "a_pos", 2 }, { "a_uv", 2 }, { "a_fill", 4 } },
    [GRADIENT] = { { "a_pos", 2 }, { "a_fill", 4 } },
    [TEXTURED_WALL] = { { "a_pos", 2 }, { "a_uv", 2 }, { "a_mul", 3 }, { "a_add", 3 } },
    [TEXTURED_FLAT] = { { "a_pos", 2 }, { "a_uv", 2 }, { "a_fill", 4 } },
    [ROUNDED_FILL] = { { "a_pos", 2 }, { "a_local_half", 4 }, { "a_fill", 4 }, { "a_params", 4 } },
    [TEXTURED_RGBA] = { { "a_pos", 2 }, { "a_local_half", 4 }, { "a_uv_params", 4 }, { "a_fill", 4 } }
};

static GLuint compile_shader(GLenum type, const char *source)
{
    if (!source) return 0;
    GLuint shader = gl.glCreateShader(type);
    if (!shader) return 0;
    gl.glShaderSource(shader, 1, &source, NULL);
    gl.glCompileShader(shader);
    int ok = 0;
    gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        gl.glGetShaderInfoLog(shader, (int)sizeof(log), NULL, log);
        fprintf(stderr, "omarchy shader compilation failed: %s\n", log);
        gl.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static int textured(int type)
{
    return type == GLYPH || type == TEXTURED_RGBA || type == TEXTURED_FLAT || type == TEXTURED_WALL;
}

static int link_program(Program *program, int type)
{
    GLuint vs = compile_shader(GL_VERTEX_SHADER, sources[type * 2]);
    if (!vs) return 0;
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, sources[type * 2 + 1]);
    GLuint id = fs ? gl.glCreateProgram() : 0;
    if (id) {
        gl.glAttachShader(id, vs);
        gl.glAttachShader(id, fs);
        for (GLuint i = 0; i < 5 && layouts[type][i].name; ++i)
            gl.glBindAttribLocation(id, i, layouts[type][i].name);
        gl.glLinkProgram(id);
    }
    gl.glDeleteShader(vs);
    if (fs) gl.glDeleteShader(fs);
    if (!id) return 0;
    int ok = 0;
    gl.glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        gl.glGetProgramInfoLog(id, (int)sizeof(log), NULL, log);
        fprintf(stderr, "omarchy program %d link failed: %s\n", type, log);
        gl.glDeleteProgram(id);
        return 0;
    }
    int projection = gl.glGetUniformLocation(id, "u_proj");
    int sampler = textured(type) ? gl.glGetUniformLocation(id, "u_atlas") : -1;
    if (projection < 0 || (textured(type) && sampler < 0)) {
        gl.glDeleteProgram(id);
        return 0;
    }
    if (program->id) gl.glDeleteProgram(program->id);
    *program = (Program){ id, projection, sampler, generation,
        gl.glGetUniformLocation(id, "u_offset"), gl.glGetUniformLocation(id, "u_scale"),
        gl.glGetUniformLocation(id, "u_alpha") };
    return 1;
}

int32_t omarchy_gl_begin_frame(uint64_t win, uint32_t width, uint32_t height,
                               float cr, float cg, float cb, float ca)
{
    Window *w = PTR(win);
    if (!w) return 0;
    w->failed = 1;
    if (!valid_size(width, height) || !make_current(w)) return 0;
    w->shared->vbytes = w->shared->ibytes = w->shared->count = 0;
    w->clip = (Clip){0};
    gl.glViewport(0, 0, (int)width, (int)height);
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDisable(GL_CULL_FACE);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glColorMask(1, 1, 1, 1);
    gl.glClearColor(cr, cg, cb, ca);
    gl.glClear(GL_COLOR_BUFFER_BIT);
    if (!w->transparent) gl.glColorMask(1, 1, 1, 0);
    w->failed = debug_errors && gl.glGetError() != 0;
    return !w->failed;
}

uint64_t omarchy_gl_atlas_revision(uint64_t win, uint64_t gen, uint32_t height)
{
    Window *w = PTR(win);
    Shared *s = w ? w->shared : NULL;
    return s && s->atlas && s->atlas_gen == gen && s->atlas_h == height
        ? s->atlas_rev : UINT64_MAX;
}

int32_t omarchy_gl_upload_atlas(uint64_t win, const uint8_t *pixels, size_t len,
                                uint32_t width, uint32_t height, uint32_t y0, uint32_t y1,
                                int32_t full_recreate, uint64_t gen, uint64_t rev)
{
    Window *w = PTR(win);
    if (!w || w->failed) return 0;
    Shared *s = w->shared;
    if (!valid_size(width, height) || current != w) goto fail;
    int full = full_recreate || gen != s->atlas_gen || !s->atlas || width != s->atlas_w || height != s->atlas_h;
    if (!full && (y0 > y1 || y1 > height)) goto fail;
    if (!full && y0 == y1) return 1;
    if (!pixels || (full ? height : y1) > len / width) goto fail;
    gl.glActiveTexture(GL_TEXTURE0);
    if (!s->atlas) gl.glGenTextures(1, &s->atlas);
    if (!s->atlas) goto fail;
    gl.glBindTexture(GL_TEXTURE_2D, s->atlas);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (full) {
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, (int)s->format, (int)width, (int)height,
                        0, s->format, GL_UNSIGNED_BYTE, pixels);
    } else {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, (int)y0, (int)width, (int)(y1 - y0),
                           s->format, GL_UNSIGNED_BYTE, pixels + (size_t)y0 * width);
    }
    if (debug_errors && gl.glGetError()) goto fail;
    s->atlas_gen = gen;
    s->atlas_rev = rev;
    s->atlas_w = width;
    s->atlas_h = height;
    return 1;
fail:
    s->atlas_w = s->atlas_h = 0;
    w->failed = 1;
    return 0;
}

uint64_t omarchy_gl_rgba_revision(uint64_t win, uint64_t gen)
{
    Window *w = PTR(win);
    Shared *s = w ? w->shared : NULL;
    return s && s->rgba_atlas && s->rgba_gen == gen ? s->rgba_rev : UINT64_MAX;
}

// Input is tightly packed straight-alpha RGBA for the specified rectangle.
int32_t omarchy_gl_upload_rgba_region(uint64_t win, const uint8_t *pixels, size_t len,
    uint32_t aw, uint32_t ah, uint32_t x, uint32_t y, uint32_t width, uint32_t height, int32_t recreate,
    uint64_t gen, uint64_t rev)
{
    Window *w = PTR(win);
    if (!w || w->failed) return 0;
    Shared *s = w->shared;
    if (!pixels || !valid_size(aw, ah) || !width || !height || width > aw || height > ah ||
        x > aw - width || y > ah - height || len / 4 / width < height || !make_current(w)) goto fail;
    int full = recreate || gen != s->rgba_gen || !s->rgba_atlas || s->rgba_w != aw || s->rgba_h != ah;
    gl.glActiveTexture(GL_TEXTURE0);
    if (!s->rgba_atlas) gl.glGenTextures(1, &s->rgba_atlas);
    if (!s->rgba_atlas) goto fail;
    gl.glBindTexture(GL_TEXTURE_2D, s->rgba_atlas);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (full) {
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, aw, ah, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    gl.glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (debug_errors && gl.glGetError()) goto fail;
    s->rgba_gen = gen;
    s->rgba_rev = rev;
    s->rgba_w = aw;
    s->rgba_h = ah;
    return 1;
fail:
    s->rgba_w = s->rgba_h = 0;
    w->failed = 1;
    return 0;
}

uint64_t omarchy_gl_wallpaper_revision(uint64_t win)
{
    Window *w = PTR(win);
    Shared *s = w ? w->shared : NULL;
    return s && s->wall_tex && s->wall_w ? s->wall_rev : UINT64_MAX;
}

static int wall_cached(Shared *s, uint32_t w, uint32_t h, uint64_t rev)
{
    return s->wall_tex && s->wall_rev == rev && s->wall_w == w && s->wall_h == h;
}

static int32_t upload_wallpaper(uint64_t win, const uint8_t *pixels,
    size_t len, uint32_t w, uint32_t h, uint64_t rev, GLenum format)
{
    Window *window = PTR(win);
    if (!window || !valid_size(w,h)) return 0;
    Shared *s = window->shared;
    if (wall_cached(s,w,h,rev)) return 1;
    if (!pixels || len / 4 / w < h || !make_current(window)) return 0;
    gl.glActiveTexture(GL_TEXTURE0);
    if (!s->wall_tex) gl.glGenTextures(1, &s->wall_tex);
    if (!s->wall_tex) return 0;
    gl.glBindTexture(GL_TEXTURE_2D, s->wall_tex);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, GL_UNSIGNED_BYTE, pixels);
    if (debug_errors && gl.glGetError()) {
        s->wall_w = s->wall_h = 0;
        return 0;
    }
    s->wall_w = w;
    s->wall_h = h;
    s->wall_rev = rev;
    return 1;
}

int32_t omarchy_gl_upload_wallpaper_rgba(uint64_t win, const uint8_t *pixels,
    size_t len, uint32_t w, uint32_t h, uint64_t rev)
{
    return upload_wallpaper(win, pixels, len, w, h, rev, GL_RGBA);
}

int32_t omarchy_gl_upload_wallpaper_xrgb_fd(uint64_t win, int32_t fd,
    uint32_t w, uint32_t h, uint64_t rev)
{
    Window *window = PTR(win);
    if (!window || !valid_size(w,h) || SIZE_MAX / 4 / w < h) return 0;
    if (wall_cached(window->shared,w,h,rev)) return 1;
    size_t len = (size_t)w * h * 4;
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || st.st_size < (off_t)len) return 0;
    const uint8_t *src = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    if (src == MAP_FAILED) return 0;
    // X is ignored by the opaque wallpaper shader. No CPU copy on SGX.
    if (window->shared->has_bgra) {
        int uploaded = upload_wallpaper(win, src, len, w, h, rev, GL_BGRA_EXT);
        munmap((void *)src, len);
        return uploaded;
    }
    uint8_t *dst = malloc(len);
    int ok = 0;
    if (dst) {
        for (size_t i = 0; i < len; i += 4) {
            uint32_t px;
            memcpy(&px, src + i, 4);
            uint32_t out = ((px & 0x00ff0000u) >> 16) | (px & 0x0000ff00u) |
                           ((px & 0x000000ffu) << 16) | 0xff000000u;
            memcpy(dst + i, &out, 4);
        }
        ok = omarchy_gl_upload_wallpaper_rgba(win, dst, len, w, h, rev);
        free(dst);
    }
    munmap((void *)src, len);
    return ok;
}

void omarchy_gl_set_scissor(uint64_t win, int32_t x, int32_t y, int32_t width, int32_t height)
{
    Window *w = PTR(win);
    if (!w) return;
    if (width < 0 || height < 0) w->failed = 1;
    else w->clip = (Clip){1, x, y, width, height};
}

void omarchy_gl_clear_scissor(uint64_t win)
{
    Window *w = PTR(win);
    if (w) w->clip = (Clip){0};
}

static void *reserve(void *data, size_t *capacity, size_t used, size_t extra)
{
    if (extra > PTRDIFF_MAX - used) return NULL;
    size_t need = used + extra;
    if (need <= *capacity) return data;
    size_t bytes = need < 1024 ? 2048 : need <= PTRDIFF_MAX / 2 ? need * 2 : need;
    void *next = realloc(data, bytes);
    if (next) *capacity = bytes;
    return next;
}

// The main thread records one complete surface at a time. Only offsets
// survive a scratch allocation, never pointers into an earlier recording.
static void *record(Window *w, int type, int stride, float pw, float ph,
                    size_t vbytes, size_t ibytes, int count)
{
    Shared *s = w->shared;
    if (w->failed || current != w || !(pw > 0 && ph > 0) ||
        (type == GLYPH && !s->atlas_h) || ((type == TEXTURED_RGBA || type == TEXTURED_FLAT) && !s->rgba_h) ||
        (type == TEXTURED_WALL && !s->wall_h)) goto fail;
    void *buf = reserve(s->vbuf, &s->vcap, s->vbytes, vbytes);
    if (!buf) goto fail;
    s->vbuf = buf;
    if (ibytes) {
        buf = reserve(s->ibuf, &s->icap, s->ibytes, ibytes);
        if (!buf) goto fail;
        s->ibuf = buf;
    }
    buf = reserve(s->draws, &s->dcap, s->count * sizeof(Draw), sizeof(Draw));
    if (!buf) goto fail;
    s->draws = buf;
    s->draws[s->count++] = (Draw){type, stride, count, s->vbytes, ibytes ? s->ibytes : 0, pw, ph, w->clip};
    void *dst = s->vbuf + s->vbytes;
    s->vbytes += vbytes;
    s->ibytes += ibytes;
    return dst;
fail:
    w->failed = 1;
    return NULL;
}

static void draw_mesh(int type, uint64_t win, const OpaqueVert *verts, size_t nv,
                            const uint16_t *indices, size_t ni, float pw, float ph)
{
    Window *w = PTR(win);
    if (!w || !ni || w->failed) return;
    if (!verts || !indices || !nv || nv > 65536 || ni % 3 || ni > PTRDIFF_MAX / sizeof(*indices))
        goto fail;
    for (size_t i = 0; i < ni; ++i)
        if (indices[i] >= nv) goto fail;
    size_t vb = nv * sizeof(*verts), ib = ni * sizeof(*indices);
    void *dst = record(w, type, sizeof(*verts), pw, ph, vb, ib, (int)ni);
    if (!dst) return;
    memcpy(dst, verts, vb);
    memcpy(w->shared->ibuf + w->shared->ibytes - ib, indices, ib);
    return;
fail:
    w->failed = 1;
}

void omarchy_gl_draw_opaque(uint64_t win, const OpaqueVert *v, size_t nv,
                            const uint16_t *idx, size_t ni, float pw, float ph)
{
    draw_mesh(OPAQUE, win, v, nv, idx, ni, pw, ph);
}

void omarchy_gl_draw_flat_blend(uint64_t win, const OpaqueVert *v, size_t nv,
                                const uint16_t *idx, size_t ni, float pw, float ph)
{
    draw_mesh(FLAT_BLEND, win, v, nv, idx, ni, pw, ph);
}

typedef struct {
    float x, y, lx, ly, hw, hh, fr, fg, fb, fa, br, bg, bb, ba, radius, border, softness, pad;
} RoundedVert;
typedef struct { float x, y, u, v, r, g, b, a; } GlyphVert;
_Static_assert(sizeof(RoundedVert) == 72 && sizeof(GlyphVert) == 32, "ES2 vertex strides");

static void expand_rounded(void *dst, const void *src, size_t n)
{
    const RoundedQuad *q = src;
    RoundedVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        float hx = q->w * 0.5f, hy = q->h * 0.5f;
        // Extend the rasterized bounds to include the outer half of the
        // coverage ramp while keeping the signed-distance box unchanged.
        float grow = (q->softness > 0.5f ? q->softness : 0.5f) + 1.0f;
        for (int k = 0; k < 4; ++k) {
            float x = (k == 1 || k == 2) ? hx + grow : -hx - grow;
            float y = k >= 2 ? hy + grow : -hy - grow;
            *v++ = (RoundedVert){ q->x + hx + x, q->y + hy + y, x, y, hx, hy,
                                  q->fr, q->fg, q->fb, q->fa, q->br, q->bg, q->bb, q->ba,
                                  q->radius, q->border_w, q->softness, q->pad };
        }
    }
}

typedef struct {
    float x, y, lx, ly, hw, hh, fr, fg, fb, fa, radius, border, softness, pad;
} FillVert;

static void expand_fill(void *dst, const void *src, size_t n)
{
    const RoundedQuad *q = src;
    FillVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        float hx = q->w * 0.5f, hy = q->h * 0.5f;
        float grow = (q->softness > 0.5f ? q->softness : 0.5f) + 1.0f;
        for (int k = 0; k < 4; ++k) {
            float x = (k == 1 || k == 2) ? hx + grow : -hx - grow;
            float y = k >= 2 ? hy + grow : -hy - grow;
            *v++ = (FillVert){ q->x + hx + x, q->y + hy + y, x, y, hx, hy,
                               q->fr, q->fg, q->fb, q->fa, q->radius, 0, q->softness, 0 };
        }
    }
}

static void expand_glyphs(void *dst, const void *src, size_t n)
{
    const GlyphQuad *q = src;
    GlyphVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        for (int k = 0; k < 4; ++k) {
            int right = k == 1 || k == 2, bottom = k >= 2;
            *v++ = (GlyphVert){ right ? q->x + q->w : q->x, bottom ? q->y + q->h : q->y,
                                right ? q->u1 : q->u0, bottom ? q->v1 : q->v0,
                                q->r, q->g, q->b, q->a };
        }
    }
}

static void expand_gradient(void *dst, const void *src, size_t n)
{
    const GradientQuad *q = src;
    OpaqueVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        float x1 = q->x + q->w, y1 = q->y + q->h;
        *v++ = (OpaqueVert){ q->x, q->y, q->tr, q->tg, q->tb, q->ta };
        *v++ = (OpaqueVert){ x1, q->y, q->tr, q->tg, q->tb, q->ta };
        *v++ = (OpaqueVert){ x1, y1, q->br, q->bg, q->bb, q->ba };
        *v++ = (OpaqueVert){ q->x, y1, q->br, q->bg, q->bb, q->ba };
    }
}

typedef void (*Expand)(void *, const void *, size_t);

static void draw_quads(Window *w, const void *quads, size_t count, float width, float height,
                       int type, size_t quad_size, size_t stride, Expand expand)
{
    if (!w || !count || w->failed) return;
    if (!quads || count > SIZE_MAX / quad_size || count > PTRDIFF_MAX / 4 / stride) {
        w->failed = 1;
        return;
    }
    const uint8_t *src = quads;
    while (count) {
        size_t n = count > MAX_QUADS ? MAX_QUADS : count;
        void *dst = record(w, type, stride, width, height, n * 4 * stride, 0, (int)(n * 6));
        if (!dst) return;
        expand(dst, src, n);
        src += n * quad_size;
        count -= n;
    }
}

void omarchy_gl_draw_gradient(uint64_t win, const GradientQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, GRADIENT, sizeof(*q), sizeof(OpaqueVert), expand_gradient);
}

void omarchy_gl_draw_rounded(uint64_t win, const RoundedQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, ROUNDED, sizeof(*q), sizeof(RoundedVert), expand_rounded);
}

static void copy_ink(void *dst, const void *src, size_t n)
{
    memcpy(dst, src, n * 4 * sizeof(GlyphVert));
}

void omarchy_gl_draw_ink(uint64_t win, const GlyphVert *v, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), v, n / 4, pw, ph, GLYPH, 4 * sizeof(*v), sizeof(*v), copy_ink);
}

void omarchy_gl_draw_glyphs(uint64_t win, const GlyphQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, GLYPH, sizeof(*q), sizeof(GlyphVert), expand_glyphs);
}

typedef struct {
    float x, y, lx, ly, hw, hh, u, v, radius, softness, r, g, b, a;
} RgbaVert;

static void expand_rgba(void *dst, const void *src, size_t n)
{
    const RgbaQuad *q = src;
    RgbaVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        float hx = q->w * 0.5f, hy = q->h * 0.5f;
        for (int k = 0; k < 4; ++k) {
            int right = k == 1 || k == 2, bottom = k >= 2;
            *v++ = (RgbaVert){right ? q->x + q->w : q->x, bottom ? q->y + q->h : q->y,
                right ? hx : -hx, bottom ? hy : -hy, hx, hy,
                right ? q->u1 : q->u0, bottom ? q->v1 : q->v0,
                q->radius, q->softness, q->r, q->g, q->b, q->a};
        }
    }
}

void omarchy_gl_draw_rgba(uint64_t win, const RgbaQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, TEXTURED_RGBA, sizeof(*q), sizeof(RgbaVert), expand_rgba);
}

void omarchy_gl_draw_rounded_fill(uint64_t win, const RoundedQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, ROUNDED_FILL, sizeof(*q), sizeof(FillVert), expand_fill);
}

static void expand_flat(void *dst, const void *src, size_t n)
{
    const RgbaQuad *q = src;
    GlyphVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        for (int k = 0; k < 4; ++k) {
            int right = k == 1 || k == 2, bottom = k >= 2;
            *v++ = (GlyphVert){right ? q->x + q->w : q->x, bottom ? q->y + q->h : q->y,
                right ? q->u1 : q->u0, bottom ? q->v1 : q->v0, q->r, q->g, q->b, q->a};
        }
    }
}

void omarchy_gl_draw_tex_flat(uint64_t win, const RgbaQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, TEXTURED_FLAT, sizeof(*q), sizeof(GlyphVert), expand_flat);
}

typedef struct { float x, y, w, h, u0, v0, u1, v1, r, g, b, ar, ag, ab; } WallQuad;
typedef struct { float x, y, u, v, r, g, b, ar, ag, ab; } WallVert;

static void expand_wall(void *dst, const void *src, size_t n)
{
    const WallQuad *q = src;
    WallVert *v = dst;
    for (size_t i = 0; i < n; ++i, ++q) {
        for (int k = 0; k < 4; ++k) {
            int right = k == 1 || k == 2, bottom = k >= 2;
            *v++ = (WallVert){right ? q->x + q->w : q->x, bottom ? q->y + q->h : q->y,
                right ? q->u1 : q->u0, bottom ? q->v1 : q->v0,
                q->r, q->g, q->b, q->ar, q->ag, q->ab};
        }
    }
}

void omarchy_gl_draw_wallpaper(uint64_t win, const WallQuad *q, size_t n, float pw, float ph)
{
    draw_quads(PTR(win), q, n, pw, ph, TEXTURED_WALL, sizeof(*q), sizeof(WallVert), expand_wall);
}

// Batch clips use bottom-left GL coordinates. Transform shared edges once
// in top-left space to preserve the two complementary slider passes.
static Clip transformed_clip(const Draw *d, Pose pose)
{
    Clip a = d->clip, b = pose.outer;
    if (!b.enabled) return a;
    if (!a.enabled) return b;
    int left = lroundf(a.x * pose.scale + pose.dx);
    int right = lroundf((a.x + a.w) * pose.scale + pose.dx);
    int bottom = d->ph - lroundf((d->ph - a.y) * pose.scale + pose.dy);
    int top = d->ph - lroundf((d->ph - a.y - a.h) * pose.scale + pose.dy);
    if (left < b.x) left = b.x;
    if (bottom < b.y) bottom = b.y;
    if (right > b.x + b.w) right = b.x + b.w;
    if (top > b.y + b.h) top = b.y + b.h;
    return (Clip){1, left, bottom, right > left ? right - left : 0, top > bottom ? top - bottom : 0};
}

static int replay(Window *w, Pose pose, int panel, int upload)
{
    Shared *s = w->shared;
    unsigned slot = s->ring_idx;
    if (!panel) slot = s->ring_idx = (slot + 1) % RING_SIZE;
    GLuint vbo = panel ? w->buffers[0] : s->ring_vbo[slot];
    GLuint ibo = panel ? w->buffers[1] : s->ring_ibo[slot];
    const Draw *draws = panel ? w->cached : s->draws;
    size_t count = panel ? w->count : s->count;
    gl.glBindBuffer(GL_ARRAY_BUFFER, vbo);
    GLuint ebo = 0, texture = 0;
    if (upload) {
        gl.glBufferData(GL_ARRAY_BUFFER, s->vbytes, s->vbuf, GL_STREAM_DRAW);
        if (s->ibytes) {
            gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo = ibo);
            gl.glBufferData(GL_ELEMENT_ARRAY_BUFFER, s->ibytes, s->ibuf, GL_STREAM_DRAW);
        }
    }
    if (debug_errors && gl.glGetError()) return 0;
    Clip clip = {0};
    int last = -1, blend = -1;
    float pw = 0, ph = 0;
    for (size_t j = 0; j < count; ++j) {
        const Draw *d = &draws[j];
        int type = d->type;
        int shader = type == FLAT_BLEND ? OPAQUE : type;
        Program *p = &s->programs[shader];
        if (type != last) {
            if ((!p->id || p->generation != generation) && !link_program(p, shader)) return 0;
            gl.glUseProgram(p->id);
            gl.glUniform2f(p->offset, pose.dx, pose.dy);
            gl.glUniform1f(p->scale, pose.scale);
            gl.glUniform1f(p->alpha, pose.alpha);
            int alpha = type != TEXTURED_WALL && (pose.alpha < 1.f || (type != OPAQUE && type != GRADIENT));
            if (alpha != blend) {
                (alpha ? gl.glEnable : gl.glDisable)(GL_BLEND);
                blend = alpha;
            }
            if (p->sampler >= 0) {
                GLuint id = type == GLYPH ? s->atlas : type == TEXTURED_WALL ? s->wall_tex : s->rgba_atlas;
                if (texture != id) gl.glBindTexture(GL_TEXTURE_2D, texture = id);
                gl.glUniform1i(p->sampler, 0);
            }
            GLuint next = shader == OPAQUE ? ibo : s->quad_ebo;
            if (next != ebo) gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo = next);
        }
        if (last != type || pw != d->pw || ph != d->ph) {
            pw = d->pw;
            ph = d->ph;
            gl.glUniform4f(p->projection, 0, 0, pw, ph);
        }
        Clip next_clip = transformed_clip(d, pose);
        if (clip.enabled != next_clip.enabled)
            (next_clip.enabled ? gl.glEnable : gl.glDisable)(GL_SCISSOR_TEST);
        if (next_clip.enabled && memcmp(&clip, &next_clip, sizeof(clip)))
            gl.glScissor(next_clip.x, next_clip.y, next_clip.w, next_clip.h);
        clip = next_clip;
        uintptr_t offset = d->vertex_offset;
        for (GLuint i = 0; i < 5; ++i) {
            int n = layouts[shader][i].width;
            if (last != type) (n ? gl.glEnableVertexAttribArray : gl.glDisableVertexAttribArray)(i);
            if (n) {
                gl.glVertexAttribPointer(i, n, GL_FLOAT, 0, d->stride, (const void *)offset);
                offset += n * sizeof(float);
            }
        }
        gl.glDrawElements(GL_TRIANGLES, d->count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)d->index_offset);
        if (debug_errors && gl.glGetError()) return 0;
        last = type;
    }
    return 1;
}

int32_t omarchy_gl_present_panel(uint64_t win, int32_t capture, float dx, float dy,
                                 float scale, float alpha, int32_t x, int32_t y, int32_t width, int32_t height)
{
    Window *w = PTR(win);
    if (!w || w != current || w->failed) return 0;
    if (capture) {
        Shared *s = w->shared;
        if (!s->count || !s->vbytes) return 0;
        size_t bytes = s->count * sizeof(Draw);
        Draw *copy = reserve(w->cached, &w->capacity, 0, bytes);
        if (!copy) return 0;
        w->cached = copy;
        memcpy(copy, s->draws, bytes);
        w->count = s->count;
        w->generation = generation;
        if (!w->buffers[0]) gl.glGenBuffers(2, w->buffers);
    }
    if (!w->buffers[0] || !w->buffers[1] || w->generation != generation) return 0;
    Pose pose = {dx, dy, scale, alpha, {1,x,y,width,height}};
    return replay(w, pose, 1, capture) && gl.eglSwapBuffers(w->display->egl, w->surface);
}

int32_t omarchy_gl_end_frame_damage(uint64_t win, const int32_t *rects, size_t count)
{
    Window *w = PTR(win);
    if (!w || w->failed) return 0;
    if (w != current || (count && !rects) || count > INT32_MAX || count > SIZE_MAX / 16 ||
        !replay(w, (Pose){.scale=1, .alpha=1}, 0, 1)) {
        w->failed = 1;
        return 0;
    }
    Display *d = w->display;
    if (count && d->damage && d->damage(d->egl, w->surface, rects, (int)count)) return 1;
    return gl.eglSwapBuffers(d->egl, w->surface);
}

int32_t omarchy_gl_end_frame(uint64_t win)
{
    return omarchy_gl_end_frame_damage(win, NULL, 0);
}

// FreeType public record prefixes. FT_Pos and FT_Fixed are C long even
// though FT_Fixed stores a 16.16 value. Private tails are never allocated here.
typedef struct { long x, y; } FT_Vector;
typedef struct { long xMin, yMin, xMax, yMax; } FT_BBox;
typedef struct { void *data; void (*finalizer)(void *); } FT_Generic;
typedef struct {
    uint32_t rows, width;
    int32_t pitch;
    uint8_t *buffer;
    uint16_t num_grays;
    uint8_t pixel_mode, palette_mode;
    void *palette;
} FT_Bitmap;
typedef struct {
    long width, height;
    long horiBearingX, horiBearingY, horiAdvance;
    long vertBearingX, vertBearingY, vertAdvance;
} FT_Glyph_Metrics;
typedef struct {
    uint16_t x_ppem, y_ppem;
    long x_scale, y_scale;
    long ascender, descender, height, max_advance;
} FT_Size_Metrics;
typedef struct {
    void *face;
    FT_Generic generic;
    FT_Size_Metrics metrics;
    void *internal;
} FT_SizeRec;
typedef struct {
    void *library, *face, *next;
    uint32_t glyph_index;
    FT_Generic generic;
    FT_Glyph_Metrics metrics;
    long linearHoriAdvance, linearVertAdvance;
    FT_Vector advance;
    uint32_t format;
    FT_Bitmap bitmap;
    int32_t bitmap_left, bitmap_top;
} FT_GlyphSlotRec;
typedef struct {
    long num_faces, face_index, face_flags, style_flags, num_glyphs;
    char *family_name, *style_name;
    int32_t num_fixed_sizes;
    void *available_sizes;
    int32_t num_charmaps;
    void *charmaps;
    FT_Generic generic;
    FT_BBox bbox;
    uint16_t units_per_EM;
    int16_t ascender, descender, height, max_advance_width, max_advance_height;
    int16_t underline_position, underline_thickness;
    FT_GlyphSlotRec *glyph;
    FT_SizeRec *size;
    void *charmap;
} FT_FaceRec;

_Static_assert((sizeof(void *) == 4 || sizeof(void *) == 8) && sizeof(long) == sizeof(void *),
               "FreeType requires Linux ILP32 or LP64");
#define FT_OFFSET(type, member, ilp32, lp64) \
    _Static_assert(offsetof(type, member) == (sizeof(void *) == 4 ? (ilp32) : (lp64)), \
                   #type "." #member " ABI mismatch")
FT_OFFSET(FT_FaceRec, glyph, 84, 152);
FT_OFFSET(FT_FaceRec, size, 88, 160);
FT_OFFSET(FT_SizeRec, metrics, 12, 24);
FT_OFFSET(FT_Size_Metrics, ascender, 12, 24);
FT_OFFSET(FT_Size_Metrics, descender, 16, 32);
FT_OFFSET(FT_Size_Metrics, height, 20, 40);
FT_OFFSET(FT_GlyphSlotRec, advance, 64, 128);
FT_OFFSET(FT_GlyphSlotRec, bitmap, 76, 152);
FT_OFFSET(FT_GlyphSlotRec, bitmap_left, 100, 192);
FT_OFFSET(FT_GlyphSlotRec, bitmap_top, 104, 196);
FT_OFFSET(FT_Bitmap, rows, 0, 0);
FT_OFFSET(FT_Bitmap, width, 4, 4);
FT_OFFSET(FT_Bitmap, pitch, 8, 8);
FT_OFFSET(FT_Bitmap, buffer, 12, 16);
FT_OFFSET(FT_Bitmap, pixel_mode, 18, 26);
#undef FT_OFFSET

typedef struct {
    void *lib;
    int (*init)(void **);
    int (*done)(void *);
    int (*new_face)(void *, const char *, long, FT_FaceRec **);
    int (*done_face)(FT_FaceRec *);
    int (*set_pixel_sizes)(FT_FaceRec *, uint32_t, uint32_t);
    int (*load_char)(FT_FaceRec *, unsigned long, int32_t);
} FreeType;
static FreeType ft;

static int load_freetype(void)
{
    if (ft.lib) return 1;
    FreeType api = {0};
    api.lib = dlopen("libfreetype.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!api.lib) return 0;
    RESOLVE(api.lib, api.init, "FT_Init_FreeType");
    RESOLVE(api.lib, api.done, "FT_Done_FreeType");
    RESOLVE(api.lib, api.new_face, "FT_New_Face");
    RESOLVE(api.lib, api.done_face, "FT_Done_Face");
    RESOLVE(api.lib, api.set_pixel_sizes, "FT_Set_Pixel_Sizes");
    RESOLVE(api.lib, api.load_char, "FT_Load_Char");
    ft = api;
    return 1;
fail:
    dlclose(api.lib);
    return 0;
}

uint64_t omarchy_ft_init(void)
{
    void *library = NULL;
    if (!load_freetype() || ft.init(&library) != 0) return 0;
    return HANDLE(library);
}

void omarchy_ft_done(uint64_t library)
{
    if (library) ft.done(PTR(library));
}

uint64_t omarchy_ft_load_face(uint64_t library, const uint8_t *path, size_t len)
{
    if (!library) return 0;
    char *name = copy_string(path, len);
    if (!name) return 0;
    FT_FaceRec *face = NULL;
    int error = ft.new_face(PTR(library), name, 0, &face);
    free(name);
    return error ? 0 : HANDLE(face);
}

void omarchy_ft_done_face(uint64_t face)
{
    if (face) ft.done_face(PTR(face));
}

int32_t omarchy_ft_measure_advance(uint64_t handle, uint32_t cp, uint32_t size, float *out)
{
    FT_FaceRec *face = PTR(handle);
    if (!face || !out || !size || ft.set_pixel_sizes(face, 0, size) ||
        ft.load_char(face, cp, 0 /* FT_LOAD_DEFAULT */) || !face->glyph ||
        !face->glyph->glyph_index) return 0;
    *out = (float)face->glyph->advance.x / 64.0f;
    return 1;
}

int32_t omarchy_ft_rasterize(uint64_t handle, uint32_t cp, uint32_t pixel_size,
                             uint8_t *out, size_t len, FtMetrics *metrics)
{
    enum { FT_LOAD_RENDER = 4, FT_PIXEL_MODE_GRAY = 2 };
    FT_FaceRec *face = PTR(handle);
    if (!metrics) return 0;
    *metrics = (FtMetrics){0};
    if (!face || !pixel_size || ft.set_pixel_sizes(face, 0, pixel_size) ||
        ft.load_char(face, (unsigned long)cp, FT_LOAD_RENDER)) return 0;
    FT_GlyphSlotRec *slot = face->glyph;
    if (!slot || !slot->glyph_index || !face->size) return 0; // .notdef
    const FT_Bitmap *b = &slot->bitmap;
    size_t rows = b->rows, width = b->width;
    // Spaces can have an advance and no bitmap.
    if (rows && width) {
        size_t pitch = (size_t)(b->pitch < 0 ? -(int64_t)b->pitch : b->pitch);
        if (!out || !b->buffer || b->pixel_mode != FT_PIXEL_MODE_GRAY ||
            pitch < width || rows > len / width || rows > SIZE_MAX / pitch) return 0;
        for (size_t y = 0; y < rows; ++y) {
            size_t source_y = b->pitch < 0 ? rows - 1 - y : y;
            memcpy(out + y * width, b->buffer + source_y * pitch, width);
        }
    }
    *metrics = (FtMetrics){
        b->width, b->rows, slot->bitmap_left, slot->bitmap_top,
        (float)slot->advance.x / 64.0f, (float)face->size->metrics.ascender / 64.0f,
        (float)face->size->metrics.height / 64.0f
    };
    return 1;
}

// Font matching runs only when the main thread resolves a font specification.
int32_t omarchy_fc_match_font(const uint8_t *family, size_t len, int32_t bold,
                              uint8_t *out, size_t cap)
{
    static void *lib, *config;
    static void *(*init)(void), *(*parse)(const uint8_t *), *(*match)(void *, void *, int *);
    static int (*add)(void *, const char *, int), (*substitute)(void *, void *, int);
    static int (*get)(const void *, const char *, int, uint8_t **);
    static void (*defaults)(void *), (*destroy)(void *), (*destroy_config)(void *);
    static int (*up_to_date)(void *);
    if (!family || !len || len == SIZE_MAX || memchr(family, 0, len) || !out) return 0;
    if (!lib) {
        lib = dlopen("libfontconfig.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return 0;
        RESOLVE(lib, init, "FcInitLoadConfigAndFonts");
        RESOLVE(lib, parse, "FcNameParse");
        RESOLVE(lib, add, "FcPatternAddInteger");
        RESOLVE(lib, substitute, "FcConfigSubstitute");
        RESOLVE(lib, defaults, "FcDefaultSubstitute");
        RESOLVE(lib, match, "FcFontMatch");
        RESOLVE(lib, get, "FcPatternGetString");
        RESOLVE(lib, destroy, "FcPatternDestroy");
        RESOLVE(lib, up_to_date, "FcConfigUptoDate");
        RESOLVE(lib, destroy_config, "FcConfigDestroy");
    }
    // Main thread only. An init is itself a fresh scan.
    typedef struct { char *name, *file; int bold; } Face;
    static Face recent[4];
    static int64_t checked = -1;
    struct timespec ts;
    int64_t now = clock_gettime(CLOCK_MONOTONIC, &ts) ? -1 :
        (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
    if (!config || checked < 0 || now < checked || now - checked >= 2000000000) {
        if (config && !up_to_date(config)) {
            destroy_config(config);
            config = NULL;
            for (size_t i = 0; i < 4; i++) {
                free(recent[i].name);
                free(recent[i].file);
                recent[i] = (Face){0};
            }
        }
        if (!config) config = init();
        if (!config) return 0;
        checked = now;
    }
    for (size_t i = 0; i < 4 && recent[i].name; ++i) {
        Face hit = recent[i];
        if (hit.bold != bold || strlen(hit.name) != len || memcmp(hit.name, family, len)) continue;
        size_t size = strlen(hit.file);
        if (size > cap) return 0;
        memmove(recent + 1, recent, i * sizeof(hit));
        recent[0] = hit;
        memcpy(out, hit.file, size);
        return (int32_t)size;
    }
    char *name = strndup((const char *)family, len);
    if (!name) return 0;
    void *pattern = parse((const uint8_t *)name);
    free(name);
    if (!pattern) return 0;
    int n = 0, result;
    if (add(pattern, "weight", bold ? 200 : 80) && substitute(config, pattern, 0)) {
        defaults(pattern);
        void *font = match(config, pattern, &result);
        if (font) {
            uint8_t *file;
            if (get(font, "file", 0, &file) == 0 && file) {
                size_t size = strlen((const char *)file);
                if (size <= cap && size <= INT32_MAX) {
                    memcpy(out, file, size);
                    n = (int)size;
                    if (len <= 1024 && size <= 4096) {
                        Face f = {strndup((const char *)family, len), strdup((const char *)file), bold};
                        if (f.name && f.file) {
                            free(recent[3].name);
                            free(recent[3].file);
                            memmove(recent + 1, recent, 3 * sizeof(f));
                            recent[0] = f;
                        } else {
                            free(f.name);
                            free(f.file);
                        }
                    }
                }
            }
            destroy(font);
        }
    }
    destroy(pattern);
    return n;
fail:
    dlclose(lib);
    lib = NULL;
    return 0;
}

#include "gles2_verify.h"

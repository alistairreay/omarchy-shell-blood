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
    GL_EXTENSIONS = 0x1F03, GL_NEAREST = 0x2600, GL_LINEAR = 0x2601, GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803,
    GL_COLOR_BUFFER_BIT = 0x4000, GL_CLAMP_TO_EDGE = 0x812F, GL_TEXTURE0 = 0x84C0, GL_TEXTURE1 = 0x84C1, GL_TEXTURE2 = 0x84C2,
    GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_STREAM_DRAW = 0x88E0,
    GL_STATIC_DRAW = 0x88E4, GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31,
    GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82,
    GL_FRAMEBUFFER = 0x8D40, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_FRAMEBUFFER_COMPLETE = 0x8CD5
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
    X(gles, void, glTexSubImage2D, (GLenum, int, int, int, int, int, GLenum, GLenum, const void *)) \
    X(gles, void, glGenFramebuffers, (int, GLuint *)) \
    X(gles, void, glDeleteFramebuffers, (int, const GLuint *)) \
    X(gles, void, glBindFramebuffer, (GLenum, GLuint)) \
    X(gles, void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, int)) \
    X(gles, GLenum, glCheckFramebufferStatus, (GLenum))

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
    GLuint thumb;
    uint8_t opaque;
} Draw;
#define MAX_THUMB_SLOTS 32
typedef struct SnapshotBuffers {
    GLuint ids[RING_SIZE * 2];
    unsigned slot;
    struct SnapshotBuffers *next;
} SnapshotBuffers;

typedef struct {
    float x, y, w, h;
    float phase, voice, pulse, dock_t;
    float r, g, b, cr, cg, cb;
    float pw, ph;
} HexGlassCmd;

typedef struct {
    SnapshotBuffers *pending;
    void *config, *context;
    GLenum format;
    GLuint quad_ebo, ring_vbo[RING_SIZE], ring_ibo[RING_SIZE];
    unsigned ring_idx;
    GLuint atlas, rgba_atlas;
    GLuint thumb_tex[MAX_THUMB_SLOTS], recording_thumb;
    uint8_t thumb_opaque[MAX_THUMB_SLOTS], recording_opaque;
    int thumb_live_count;
    GLuint wall_tex;
    uint32_t wall_w, wall_h;
    uint64_t wall_rev;
    GLuint bar_blur_tex;
    uint64_t bar_blur_rev;
    GLuint wall_wipe_prog, wall_quad_vbo;
    int wall_wipe_u_old, wall_wipe_u_blur, wall_wipe_u_new, wall_wipe_u_wipe, wall_wipe_u_focus;
    GLuint hex_glass_prog, hex_glass_vbo;
    int hex_u_proj, hex_u_half, hex_u_state, hex_u_accent, hex_u_cyan;
    HexGlassCmd hex_glass;
    int hex_glass_active;
    GLuint wall_cur_tex, wall_old_tex, wall_stage_tex, wall_blur_tex;
    uint32_t wall_cur_w, wall_cur_h, wall_old_w, wall_old_h, wall_stage_w, wall_stage_h;
    GLuint reveal_fbo, reveal_old_tex, reveal_new_tex, reveal_prog, reveal_quad_vbo;
    GLuint reveal_blit_prog, reveal_mesh_ibo;
    uint32_t reveal_old_w, reveal_old_h, reveal_new_w, reveal_new_h;
    int reveal_u_old, reveal_u_new, reveal_u_size, reveal_u_center, reveal_u_circle, reveal_u_ring;
    int reveal_blit_u_tex, reveal_blit_u_inv;
    void *reveal_owner;
    uint32_t atlas_w, atlas_h, rgba_w, rgba_h;
    int atlas_filter;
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
    uint32_t width, height;
    int transparent, failed;
    Clip clip;
    // Immutable between captures. Geometry lives in dedicated GPU buffers,
    // independent of all other windows sharing the streaming ring.
    SnapshotBuffers *buffers;
    Draw *cached;
    size_t capacity, count;
    uint64_t generation;
    HexGlassCmd cached_hex_glass;
    int cached_hex_glass_active;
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

// Only drain on the owning context. EGL sharing may have failed.
static void drain_buffers(Shared *s, int bound)
{
    while (s->pending) {
        SnapshotBuffers *b = s->pending;
        s->pending = b->next;
        if (bound) gl.glDeleteBuffers(RING_SIZE * 2, b->ids);
        free(b);
    }
}

static int make_current(Window *w)
{
    if (current == w) return 1;
    if (!w->surface || !gl.eglMakeCurrent(w->display->egl, w->surface, w->surface,
                                          w->shared->context)) return 0;
    current = w;
    drain_buffers(w->shared, 1);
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
    // Never bind a parked wl_surface to release its VBOs.
    if (w->buffers) {
        Shared *s = w->shared;
        w->buffers->next = s->pending;
        s->pending = w->buffers;
        w->buffers = NULL;
        if (current && current->shared == s) drain_buffers(s, 1);
    }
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
    w->width = 0;
    w->height = 0;
    return ok;
}

static int create_swapchain(Window *w, uint32_t width, uint32_t height)
{
    w->window = gl.wl_egl_window_create(w->wl_surface, (int)width, (int)height);
    if (!w->window) return 0;
    w->surface = gl.eglCreateWindowSurface(w->display->egl, w->shared->config, w->window, NULL);
    if (!make_current(w)) return 0;
    if (!gl.eglSwapInterval(w->display->egl, 0)) return 0;
    w->width = width;
    w->height = height;
    return 1;
}

void omarchy_gl_theme_reveal_finish(uint64_t win);

void omarchy_gl_destroy_window(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    if (w->shared && w->shared->reveal_owner == w) omarchy_gl_theme_reveal_finish(win);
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
static void delete_thumbs(Shared *s)
{
    for (int i = 0; i < MAX_THUMB_SLOTS; ++i) {
        if (s->thumb_tex[i]) gl.glDeleteTextures(1, &s->thumb_tex[i]);
        s->thumb_tex[i] = 0;
        s->thumb_opaque[i] = 0;
    }
    s->thumb_live_count = 0;
}

void omarchy_gl_destroy_thumbs(uint64_t win)
{
    Window *w = PTR(win);
    if (w && w->shared->thumb_live_count && make_current(w)) delete_thumbs(w->shared);
}

int32_t omarchy_gl_thumb_count(uint64_t win)
{
    Window *w = PTR(win);
    return w ? w->shared->thumb_live_count : 0;
}

int32_t omarchy_gl_upload_thumb(uint64_t win, uint32_t slot, const uint8_t *rgba,
                                size_t len, uint32_t width, uint32_t height)
{
    Window *w = PTR(win);
    if (!w || slot >= MAX_THUMB_SLOTS || !rgba || !width || !height || width > 640 || height > 480 ||
        len != (size_t)4 * width * height || !make_current(w)) return 0;
    Shared *s = w->shared;
    GLuint *id = &s->thumb_tex[slot];
    if (!*id) {
        gl.glGenTextures(1, id);
        if (!*id) return 0;
        ++s->thumb_live_count;
    }
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, *id);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    while (gl.glGetError() != 0) {}
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (gl.glGetError()) {
        gl.glDeleteTextures(1,id);
        *id = 0;
        --s->thumb_live_count;
        return 0;
    }
    uint8_t opaque = 1;
    for (size_t i = 3; i < len; i += 4) {
        if (rgba[i] != 255) { opaque = 0; break; }
    }
    s->thumb_opaque[slot] = opaque;
    return 1;
}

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
            drain_buffers(s, 1);
            gl.glUseProgram(0);
            for (int j = 0; j < PROGRAM_COUNT; ++j)
                if (s->programs[j].id) gl.glDeleteProgram(s->programs[j].id);
            delete_buffers(s);
            delete_thumbs(s);
            gl.glDeleteTextures(1, &s->atlas);
            gl.glDeleteTextures(1, &s->rgba_atlas);
            gl.glDeleteTextures(1, &s->wall_tex);
            if (s->bar_blur_tex) gl.glDeleteTextures(1, &s->bar_blur_tex);
            if (s->wall_cur_tex) gl.glDeleteTextures(1, &s->wall_cur_tex);
            if (s->wall_old_tex) gl.glDeleteTextures(1, &s->wall_old_tex);
            if (s->wall_stage_tex) gl.glDeleteTextures(1, &s->wall_stage_tex);
            if (s->wall_blur_tex) gl.glDeleteTextures(1, &s->wall_blur_tex);
            if (s->wall_wipe_prog) gl.glDeleteProgram(s->wall_wipe_prog);
            if (s->wall_quad_vbo) gl.glDeleteBuffers(1, &s->wall_quad_vbo);
            if (s->hex_glass_prog) gl.glDeleteProgram(s->hex_glass_prog);
            if (s->hex_glass_vbo) gl.glDeleteBuffers(1, &s->hex_glass_vbo);
            if (s->reveal_old_tex) gl.glDeleteTextures(1, &s->reveal_old_tex);
            if (s->reveal_new_tex) gl.glDeleteTextures(1, &s->reveal_new_tex);
            if (s->reveal_fbo) gl.glDeleteFramebuffers(1, &s->reveal_fbo);
            if (s->reveal_prog) gl.glDeleteProgram(s->reveal_prog);
            if (s->reveal_quad_vbo) gl.glDeleteBuffers(1, &s->reveal_quad_vbo);
            if (s->reveal_blit_prog) gl.glDeleteProgram(s->reveal_blit_prog);
            if (s->reveal_mesh_ibo) gl.glDeleteBuffers(1, &s->reveal_mesh_ibo);
            gl.eglMakeCurrent(d->egl, NULL, NULL, NULL);
        }
        drain_buffers(s, 0);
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
            delete_thumbs(s);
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
    if (w->window && w->surface) {
        // Resize the live Wayland EGL window in place so Mesa (including
        // MESA_GL_PREROTATE) retains its existing EGLSurface and CMA buffers
        // across orientation changes instead of churning swapchain memory.
        release_snapshot(w);
        gl.wl_egl_window_resize(w->window, (int)width, (int)height, 0, 0);
        w->width = width;
        w->height = height;
        return 1;
    }
    if (!w->wl_surface) return 0;
    return w->display && w->shared && drop_swapchain(w) &&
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
    w->shared->hex_glass_active = 0;
    if (!w->width) w->width = width;
    if (!w->height) w->height = height;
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
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        s->atlas_filter = GL_NEAREST;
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

void omarchy_gl_destroy_wallpaper(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    Shared *s = w->shared;
    if (s->wall_tex) {
        if (!make_current(w)) return;
        gl.glDeleteTextures(1, &s->wall_tex);
    }
    s->wall_tex = s->wall_w = s->wall_h = s->wall_rev = 0;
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
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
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

void omarchy_gl_destroy_bar_blur(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    Shared *s = w->shared;
    if (s->bar_blur_tex) {
        if (!make_current(w)) return;
        gl.glDeleteTextures(1, &s->bar_blur_tex);
    }
    s->bar_blur_tex = 0;
    s->bar_blur_rev = 0;
}

int32_t omarchy_gl_upload_bar_blur_rgba(uint64_t win, const uint8_t *pixels,
    size_t len, uint32_t w, uint32_t h, uint64_t rev)
{
    Window *window = PTR(win);
    if (!window || !w || !h || w > 512 || h > 64) return 0;
    Shared *s = window->shared;
    if (s->bar_blur_tex && s->bar_blur_rev == rev) return 1;
    if (!pixels || len < (size_t)4 * w * h || !make_current(window)) return 0;
    gl.glActiveTexture(GL_TEXTURE0);
    if (!s->bar_blur_tex) gl.glGenTextures(1, &s->bar_blur_tex);
    if (!s->bar_blur_tex) return 0;
    gl.glBindTexture(GL_TEXTURE_2D, s->bar_blur_tex);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (int)w, (int)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (debug_errors && gl.glGetError()) return 0;
    s->bar_blur_rev = rev;
    return 1;
}

int32_t omarchy_gl_upload_bar_blur_fd(uint64_t win, int32_t fd, uint32_t byte_offset,
    uint32_t w, uint32_t h, uint64_t rev)
{
    Window *window = PTR(win);
    if (!window || !w || !h || w > 512 || h > 64) return 0;
    if (window->shared->bar_blur_tex && window->shared->bar_blur_rev == rev) return 1;
    size_t need = (size_t)byte_offset + (size_t)4 * w * h;
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || st.st_size < (off_t)need) return 0;
    const uint8_t *src = mmap(NULL, need, PROT_READ, MAP_PRIVATE, fd, 0);
    if (src == MAP_FAILED) return 0;
    int32_t ok = omarchy_gl_upload_bar_blur_rgba(win, src + byte_offset, (size_t)4 * w * h, w, h, rev);
    munmap((void *)src, need);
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
        (type == GLYPH && !s->atlas_h) || ((type == TEXTURED_RGBA || type == TEXTURED_FLAT) && !s->rgba_h && !s->recording_thumb) ||
        (type == TEXTURED_WALL && !s->wall_h && !s->recording_thumb)) goto fail;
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
    s->draws[s->count++] = (Draw){type, stride, count, s->vbytes, ibytes ? s->ibytes : 0, pw, ph, w->clip, s->recording_thumb, s->recording_opaque};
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

void omarchy_gl_draw_thumb(uint64_t win, uint32_t slot, const RgbaQuad *q, size_t n, float pw, float ph)
{
    Window *w = PTR(win);
    if (!w || !q || !n || slot >= MAX_THUMB_SLOTS || !w->shared->thumb_tex[slot]) return;
    w->shared->recording_thumb = w->shared->thumb_tex[slot];
    w->shared->recording_opaque = w->shared->thumb_opaque[slot];
    if (q->radius > 0) omarchy_gl_draw_rgba(win, q, n, pw, ph);
    else omarchy_gl_draw_tex_flat(win, q, n, pw, ph);
    w->shared->recording_thumb = 0;
    w->shared->recording_opaque = 0;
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

void omarchy_gl_draw_bar_blur(uint64_t win, const WallQuad *q, size_t n, float pw, float ph)
{
    Window *w = PTR(win);
    if (!w || !q || !n || !w->shared->bar_blur_tex) return;
    w->shared->recording_thumb = w->shared->bar_blur_tex;
    draw_quads(w, q, n, pw, ph, TEXTURED_WALL, sizeof(*q), sizeof(WallVert), expand_wall);
    w->shared->recording_thumb = 0;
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

static void draw_hex_glass_overlay(Window *w, Pose pose, const HexGlassCmd *hg);

static int replay_scaled(Window *w, Pose pose, int panel, int upload, float clip_sx, float clip_sy)
{
    Shared *s = w->shared;
    unsigned slot = panel ? w->buffers->slot : s->ring_idx;
    if (!panel) slot = s->ring_idx = (slot + 1) % RING_SIZE;
    GLuint vbo = panel ? w->buffers->ids[slot * 2] : s->ring_vbo[slot];
    GLuint ibo = panel ? w->buffers->ids[slot * 2 + 1] : s->ring_ibo[slot];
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
            int crisp_glyph = (type == GLYPH && fabsf(pose.scale - 1.0f) < 0.001f);
            float udx = crisp_glyph ? floorf(pose.dx + 0.5f) : pose.dx;
            float udy = crisp_glyph ? floorf(pose.dy + 0.5f) : pose.dy;
            gl.glUniform2f(p->offset, udx, udy);
            gl.glUniform1f(p->scale, pose.scale);
            gl.glUniform1f(p->alpha, pose.alpha);
            if (p->sampler >= 0) {
                gl.glUniform1i(p->sampler, 0);
            }
            GLuint next = shader == OPAQUE ? ibo : s->quad_ebo;
            if (next != ebo) gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo = next);
        }
        int alpha = type != TEXTURED_WALL && !(type == TEXTURED_FLAT && d->opaque && pose.alpha >= 1.f) &&
                    (pose.alpha < 1.f || (type != OPAQUE && type != GRADIENT));
        if (alpha != blend) {
            (alpha ? gl.glEnable : gl.glDisable)(GL_BLEND);
            blend = alpha;
        }
        if (p->sampler >= 0) {
            GLuint id = d->thumb ? d->thumb : type == GLYPH ? s->atlas :
                        type == TEXTURED_WALL ? s->wall_tex : s->rgba_atlas;
            if (texture != id) gl.glBindTexture(GL_TEXTURE_2D, texture = id);
            if (type == GLYPH && id == s->atlas && id != 0) {
                int want_filter = (fabsf(pose.scale - 1.0f) < 0.001f && clip_sx > 0.99f) ? GL_NEAREST : GL_LINEAR;
                if (s->atlas_filter != want_filter) {
                    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, want_filter);
                    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, want_filter);
                    s->atlas_filter = want_filter;
                }
            }
        }
        if (last != type || pw != d->pw || ph != d->ph) {
            pw = d->pw;
            ph = d->ph;
            gl.glUniform4f(p->projection, 0, 0, pw, ph);
        }
        Clip next_clip = transformed_clip(d, pose);
        if (next_clip.enabled && (clip_sx != 1.0f || clip_sy != 1.0f)) {
            int x0 = (int)floorf((float)next_clip.x * clip_sx);
            int y0 = (int)floorf((float)next_clip.y * clip_sy);
            int x1 = (int)ceilf((float)(next_clip.x + next_clip.w) * clip_sx);
            int y1 = (int)ceilf((float)(next_clip.y + next_clip.h) * clip_sy);
            next_clip.x = x0;
            next_clip.y = y0;
            next_clip.w = x1 > x0 ? x1 - x0 : 0;
            next_clip.h = y1 > y0 ? y1 - y0 : 0;
        }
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
    const HexGlassCmd *hg = panel
        ? (w->cached_hex_glass_active ? &w->cached_hex_glass : NULL)
        : (s->hex_glass_active ? &s->hex_glass : NULL);
    if (hg) draw_hex_glass_overlay(w, pose, hg);
    return 1;
}

static int replay(Window *w, Pose pose, int panel, int upload)
{
    return replay_scaled(w, pose, panel, upload, 1.0f, 1.0f);
}

static int commit_panel_capture(Window *w)
{
    Shared *s = w->shared;
    if (!s->count || !s->vbytes) return 0;
    size_t bytes = s->count * sizeof(Draw);
    Draw *copy = reserve(w->cached, &w->capacity, 0, bytes);
    if (!copy) return 0;
    w->cached = copy;
    memcpy(copy, s->draws, bytes);
    w->count = s->count;
    w->generation = generation;
    w->cached_hex_glass = s->hex_glass;
    w->cached_hex_glass_active = s->hex_glass_active;
    if (!w->buffers) {
        w->buffers = calloc(1, sizeof(*w->buffers));
        if (!w->buffers) return 0;
        gl.glGenBuffers(RING_SIZE * 2, w->buffers->ids);
    } else {
        w->buffers->slot = (w->buffers->slot + 1) % RING_SIZE;
    }
    return 1;
}

int32_t omarchy_gl_present_panel(uint64_t win, int32_t capture, float dx, float dy,
                                 float scale, float alpha, int32_t x, int32_t y, int32_t width, int32_t height)
{
    Window *w = PTR(win);
    if (!w || w != current || w->failed) return 0;
    if (capture && !commit_panel_capture(w)) return 0;
    if (!w->buffers || !w->buffers->ids[w->buffers->slot * 2] || !w->buffers->ids[w->buffers->slot * 2 + 1] || w->generation != generation) return 0;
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
    enum { FT_LOAD_TARGET_LIGHT = 0x10000 };
    FT_FaceRec *face = PTR(handle);
    if (!face || !out || !size || ft.set_pixel_sizes(face, 0, size) ||
        ft.load_char(face, cp, FT_LOAD_TARGET_LIGHT) || !face->glyph ||
        !face->glyph->glyph_index) return 0;
    *out = (float)face->glyph->advance.x / 64.0f;
    return 1;
}

int32_t omarchy_ft_rasterize(uint64_t handle, uint32_t cp, uint32_t pixel_size,
                             uint8_t *out, size_t len, FtMetrics *metrics)
{
    enum { FT_LOAD_RENDER = 4, FT_LOAD_TARGET_LIGHT = 0x10000, FT_PIXEL_MODE_GRAY = 2 };
    FT_FaceRec *face = PTR(handle);
    if (!metrics) return 0;
    *metrics = (FtMetrics){0};
    if (!face || !pixel_size || ft.set_pixel_sizes(face, 0, pixel_size) ||
        ft.load_char(face, (unsigned long)cp, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) return 0;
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


/* -------------------------------------------------------------------------
 * Wave 13: Locked 60 FPS GPU Wallpaper Diagonal Center-Reveal + 4-band upload
 * ------------------------------------------------------------------------- */
static const char WALL_WIPE_VS[] =
    "#version 100\n"
    "precision highp float;\n"
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "uniform vec4 u_wipe;\n"
    "varying highp vec2 v_uv;\n"
    "varying highp float v_dx;\n"
    "void main() {\n"
    "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "    v_uv = a_uv;\n"
    "    v_dx = (a_uv.x - 0.5) * u_wipe.z + u_wipe.y * (a_uv.y - 0.5) * u_wipe.w;\n"
    "}\n";

static const char WALL_WIPE_FS[] =
    "#version 100\n"
    "precision mediump float;\n"
    "uniform sampler2D u_old;\n"
    "uniform sampler2D u_blur;\n"
    "uniform sampler2D u_new;\n"
    "uniform highp vec4 u_wipe;\n"
    "uniform highp vec4 u_focus;\n"
    "varying highp vec2 v_uv;\n"
    "varying highp float v_dx;\n"
    "void main() {\n"
    "    highp float ax = abs(v_dx);\n"
    "    highp float d_out = u_wipe.x - ax;\n"
    "    highp float d_in = u_focus.x - ax;\n"
    "    float m_out = clamp(d_out * (u_focus.w * 36.0) + 0.5, 0.0, 1.0);\n"
    "    float m_in = clamp(d_in * u_focus.w + 0.5, 0.0, 1.0);\n"
    "    float e_out = max(0.0, 1.0 - abs(d_out) * (u_focus.w * 12.0));\n"
    "    float e_in = max(0.0, 1.0 - abs(d_in) * (u_focus.w * 1.8));\n"
    "    vec3 c_old = texture2D(u_old, v_uv).rgb;\n"
    "    vec3 c_blur = texture2D(u_blur, v_uv).rgb;\n"
    "    vec3 c_new = texture2D(u_new, v_uv).rgb;\n"
    "    vec3 inner = mix(c_blur, c_new, m_in) + vec3(0.11, 0.14, 0.18) * (e_in * e_in * u_focus.z);\n"
    "    vec3 col = mix(c_old, inner, m_out) + vec3(0.22, 0.26, 0.32) * (e_out * e_out * u_focus.y);\n"
    "    gl_FragColor = vec4(col, 1.0);\n"
    "}\n";

static int ensure_wall_wipe_program(Shared *s)
{
    if (s->wall_wipe_prog && s->wall_quad_vbo) return 1;
    if (!gl.glCreateShader || !gl.glCreateProgram) return 0;
    GLuint vs = compile_shader(GL_VERTEX_SHADER, WALL_WIPE_VS);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, WALL_WIPE_FS);
    if (!vs || !fs) {
        if (vs) gl.glDeleteShader(vs);
        if (fs) gl.glDeleteShader(fs);
        return 0;
    }
    GLuint prog = gl.glCreateProgram();
    gl.glAttachShader(prog, vs);
    gl.glAttachShader(prog, fs);
    gl.glBindAttribLocation(prog, 0, "a_pos");
    gl.glBindAttribLocation(prog, 1, "a_uv");
    gl.glLinkProgram(prog);
    gl.glDeleteShader(vs);
    gl.glDeleteShader(fs);
    int ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        gl.glGetProgramInfoLog(prog, (int)sizeof(log), NULL, log);
        fprintf(stderr, "omarchy theme reveal link failed: %s\n", log);
        gl.glDeleteProgram(prog);
        return 0;
    }
    static const float quad[16] = {
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 1.0f,
    };
    GLuint vbo = 0;
    gl.glGenBuffers(1, &vbo);
    if (!vbo) { gl.glDeleteProgram(prog); return 0; }
    gl.glBindBuffer(GL_ARRAY_BUFFER, vbo);
    gl.glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)sizeof(quad), quad, GL_STATIC_DRAW);

    s->wall_wipe_prog = prog;
    s->wall_quad_vbo = vbo;
    s->wall_wipe_u_old = gl.glGetUniformLocation(prog, "u_old");
    s->wall_wipe_u_blur = gl.glGetUniformLocation(prog, "u_blur");
    s->wall_wipe_u_new = gl.glGetUniformLocation(prog, "u_new");
    s->wall_wipe_u_wipe = gl.glGetUniformLocation(prog, "u_wipe");
    s->wall_wipe_u_focus = gl.glGetUniformLocation(prog, "u_focus");
    return 1;
}

static void bgra_to_rgba_rows(const uint8_t *src, uint8_t *dst, size_t nbytes)
{
    for (size_t i = 0; i < nbytes; i += 4) {
        dst[i + 0] = src[i + 2];
        dst[i + 1] = src[i + 1];
        dst[i + 2] = src[i + 0];
        dst[i + 3] = 255;
    }
}

#define WALL_BLUR_W 256u
#define WALL_BLUR_H 192u

static void box_blur_h(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int r)
{
    uint32_t div = (uint32_t)(2 * r + 1);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t *row = src + (size_t)y * w * 4;
        uint8_t *out = dst + (size_t)y * w * 4;
        uint32_t s0 = 0, s1 = 0, s2 = 0;
        for (int k = -r; k <= r; ++k) {
            int sx = k < 0 ? 0 : (k >= (int)w ? (int)w - 1 : k);
            const uint8_t *p = row + (size_t)sx * 4;
            s0 += p[0]; s1 += p[1]; s2 += p[2];
        }
        for (uint32_t x = 0; x < w; ++x) {
            out[x * 4 + 0] = (uint8_t)(s0 / div);
            out[x * 4 + 1] = (uint8_t)(s1 / div);
            out[x * 4 + 2] = (uint8_t)(s2 / div);
            out[x * 4 + 3] = 255;
            int rm = (int)x - r; if (rm < 0) rm = 0;
            int ad = (int)x + r + 1; if (ad >= (int)w) ad = (int)w - 1;
            const uint8_t *pr = row + (size_t)rm * 4;
            const uint8_t *pa = row + (size_t)ad * 4;
            s0 += pa[0] - pr[0]; s1 += pa[1] - pr[1]; s2 += pa[2] - pr[2];
        }
    }
}

static void box_blur_v(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t h, int r)
{
    uint32_t div = (uint32_t)(2 * r + 1);
    size_t stride = (size_t)w * 4;
    for (uint32_t x = 0; x < w; ++x) {
        uint32_t s0 = 0, s1 = 0, s2 = 0;
        for (int k = -r; k <= r; ++k) {
            int sy = k < 0 ? 0 : (k >= (int)h ? (int)h - 1 : k);
            const uint8_t *p = src + (size_t)sy * stride + (size_t)x * 4;
            s0 += p[0]; s1 += p[1]; s2 += p[2];
        }
        for (uint32_t y = 0; y < h; ++y) {
            uint8_t *o = dst + (size_t)y * stride + (size_t)x * 4;
            o[0] = (uint8_t)(s0 / div);
            o[1] = (uint8_t)(s1 / div);
            o[2] = (uint8_t)(s2 / div);
            o[3] = 255;
            int rm = (int)y - r; if (rm < 0) rm = 0;
            int ad = (int)y + r + 1; if (ad >= (int)h) ad = (int)h - 1;
            const uint8_t *pr = src + (size_t)rm * stride + (size_t)x * 4;
            const uint8_t *pa = src + (size_t)ad * stride + (size_t)x * 4;
            s0 += pa[0] - pr[0]; s1 += pa[1] - pr[1]; s2 += pa[2] - pr[2];
        }
    }
}

static void upload_wall_blur_tex(Shared *s, const uint8_t *src, uint32_t sw, uint32_t sh)
{
    size_t nbytes = (size_t)WALL_BLUR_W * WALL_BLUR_H * 4;
    uint8_t *buf_a = malloc(nbytes);
    uint8_t *buf_b = malloc(nbytes);
    if (!buf_a || !buf_b) { free(buf_a); free(buf_b); return; }
    for (uint32_t y = 0; y < WALL_BLUR_H; ++y) {
        uint32_t sy = (uint32_t)(((uint64_t)y * sh) / WALL_BLUR_H);
        if (sy >= sh) sy = sh - 1;
        const uint8_t *srow = src + (size_t)sy * sw * 4;
        uint8_t *drow = buf_a + (size_t)y * WALL_BLUR_W * 4;
        for (uint32_t x = 0; x < WALL_BLUR_W; ++x) {
            uint32_t sx = (uint32_t)(((uint64_t)x * sw) / WALL_BLUR_W);
            if (sx >= sw) sx = sw - 1;
            const uint8_t *p = srow + (size_t)sx * 4;
            if (s->has_bgra) {
                drow[x * 4 + 0] = p[0]; drow[x * 4 + 1] = p[1]; drow[x * 4 + 2] = p[2]; drow[x * 4 + 3] = 255;
            } else {
                drow[x * 4 + 0] = p[2]; drow[x * 4 + 1] = p[1]; drow[x * 4 + 2] = p[0]; drow[x * 4 + 3] = 255;
            }
        }
    }
    /* Two separable passes (r=4) on 256x192 -> smooth ~14 logical-px Gaussian frost in ~1 ms */
    box_blur_h(buf_a, buf_b, WALL_BLUR_W, WALL_BLUR_H, 4);
    box_blur_v(buf_b, buf_a, WALL_BLUR_W, WALL_BLUR_H, 4);
    box_blur_h(buf_a, buf_b, WALL_BLUR_W, WALL_BLUR_H, 4);
    box_blur_v(buf_b, buf_a, WALL_BLUR_W, WALL_BLUR_H, 4);
    free(buf_b);

    if (!s->wall_blur_tex) gl.glGenTextures(1, &s->wall_blur_tex);
    if (s->wall_blur_tex) {
        GLenum fmt = s->has_bgra ? GL_BGRA_EXT : GL_RGBA;
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, s->wall_blur_tex);
        gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, (int)fmt, (int)WALL_BLUR_W, (int)WALL_BLUR_H, 0, fmt, GL_UNSIGNED_BYTE, buf_a);
    }
    free(buf_a);
}

int32_t omarchy_gl_wall_begin_transition(uint64_t win, int32_t fd, uint32_t w, uint32_t h, int32_t animate)
{
    Window *window = PTR(win);
    if (!window || !valid_size(w, h) || SIZE_MAX / 4 / w < h || fd < 0) return 0;
    Shared *s = window->shared;
    if (!make_current(window) || !ensure_wall_wipe_program(s)) return 0;

    size_t len = (size_t)w * h * 4;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)len) return 0;
    const uint8_t *src = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    if (src == MAP_FAILED) return 0;

    if (s->wall_stage_tex) {
        gl.glDeleteTextures(1, &s->wall_stage_tex);
        s->wall_stage_tex = s->wall_stage_w = s->wall_stage_h = 0;
    }
    if (animate && s->wall_cur_tex) {
        if (s->wall_old_tex) gl.glDeleteTextures(1, &s->wall_old_tex);
        s->wall_old_tex = s->wall_cur_tex;
        s->wall_old_w = s->wall_cur_w;
        s->wall_old_h = s->wall_cur_h;
        s->wall_cur_tex = 0;
    } else if (s->wall_old_tex) {
        gl.glDeleteTextures(1, &s->wall_old_tex);
        s->wall_old_tex = s->wall_old_w = s->wall_old_h = 0;
    }

    if (!s->wall_cur_tex) gl.glGenTextures(1, &s->wall_cur_tex);
    if (!s->wall_cur_tex) { munmap((void *)src, len); return 0; }
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, s->wall_cur_tex);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    if (s->has_bgra) {
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, (int)w, (int)h, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, src);
    } else {
        uint8_t *tmp = malloc(len);
        if (!tmp) { munmap((void *)src, len); return 0; }
        bgra_to_rgba_rows(src, tmp, len);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (int)w, (int)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
        free(tmp);
    }
    if (animate && s->wall_old_tex) {
        upload_wall_blur_tex(s, src, w, h);
    } else if (s->wall_blur_tex) {
        gl.glDeleteTextures(1, &s->wall_blur_tex);
        s->wall_blur_tex = 0;
    }
    munmap((void *)src, len);
    if (debug_errors && gl.glGetError()) return 0;
    s->wall_cur_w = w;
    s->wall_cur_h = h;
    return 1;
}

int32_t omarchy_gl_wall_upload_band(uint64_t win, int32_t fd, uint32_t w, uint32_t h,
                                    uint32_t band, uint32_t total_bands)
{
    Window *window = PTR(win);
    if (!window || !valid_size(w, h) || SIZE_MAX / 4 / w < h || fd < 0 || !total_bands || band >= total_bands)
        return 0;
    Shared *s = window->shared;
    if (!make_current(window)) return 0;

    size_t len = (size_t)w * h * 4;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)len) return 0;
    const uint8_t *src = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    if (src == MAP_FAILED) return 0;

    GLenum fmt = s->has_bgra ? GL_BGRA_EXT : GL_RGBA;
    gl.glActiveTexture(GL_TEXTURE0);
    if (band == 0 || !s->wall_stage_tex || s->wall_stage_w != w || s->wall_stage_h != h) {
        if (!s->wall_stage_tex) gl.glGenTextures(1, &s->wall_stage_tex);
        if (!s->wall_stage_tex) { munmap((void *)src, len); return 0; }
        gl.glBindTexture(GL_TEXTURE_2D, s->wall_stage_tex);
        gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, (int)fmt, (int)w, (int)h, 0, fmt, GL_UNSIGNED_BYTE, NULL);
        s->wall_stage_w = w;
        s->wall_stage_h = h;
    } else {
        gl.glBindTexture(GL_TEXTURE_2D, s->wall_stage_tex);
        gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    }

    uint32_t y0 = (uint32_t)(((uint64_t)h * band) / total_bands);
    uint32_t y1 = (uint32_t)(((uint64_t)h * (band + 1)) / total_bands);
    uint32_t bh = y1 - y0;
    if (bh > 0) {
        const uint8_t *band_src = src + (size_t)y0 * w * 4;
        if (s->has_bgra) {
            gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, (int)y0, (int)w, (int)bh, GL_BGRA_EXT, GL_UNSIGNED_BYTE, band_src);
        } else {
            size_t bbytes = (size_t)bh * w * 4;
            uint8_t *tmp = malloc(bbytes);
            if (!tmp) { munmap((void *)src, len); return 0; }
            bgra_to_rgba_rows(band_src, tmp, bbytes);
            gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, (int)y0, (int)w, (int)bh, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
            free(tmp);
        }
    }
    munmap((void *)src, len);
    if (debug_errors && gl.glGetError()) return 0;

    if (band + 1 == total_bands) {
        if (s->wall_cur_tex) gl.glDeleteTextures(1, &s->wall_cur_tex);
        s->wall_cur_tex = s->wall_stage_tex;
        s->wall_cur_w = s->wall_stage_w;
        s->wall_cur_h = s->wall_stage_h;
        s->wall_stage_tex = s->wall_stage_w = s->wall_stage_h = 0;
        return 2;
    }
    return 1;
}

int32_t omarchy_gl_wall_present(uint64_t win, float progress, float slant)
{
    Window *w = PTR(win);
    if (!w || !w->width || !w->height) return 0;
    Shared *s = w->shared;
    if (!s->wall_cur_tex || !make_current(w) || !ensure_wall_wipe_program(s)) return 0;

    gl.glViewport(0, 0, (int)w->width, (int)w->height);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glDisable(GL_BLEND);
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDisable(GL_CULL_FACE);
    gl.glColorMask(1, 1, 1, 1);

    gl.glUseProgram(s->wall_wipe_prog);
    GLuint tex_blur = (s->wall_blur_tex && progress < 1.0f) ? s->wall_blur_tex : s->wall_cur_tex;
    GLuint tex_old = (s->wall_old_tex && progress < 0.62f) ? s->wall_old_tex : tex_blur;
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, tex_old);
    gl.glUniform1i(s->wall_wipe_u_old, 0);
    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, tex_blur);
    gl.glUniform1i(s->wall_wipe_u_blur, 1);
    gl.glActiveTexture(GL_TEXTURE2);
    gl.glBindTexture(GL_TEXTURE_2D, s->wall_cur_tex);
    gl.glUniform1i(s->wall_wipe_u_new, 2);

    float fw = (float)w->width, fh = (float)w->height;
    float feather = fw * 0.055f;
    if (feather < 4.0f) feather = 4.0f;
    float inv_feather = 1.0f / feather;
    float spread_out, spread_in, eg_out = 0.0f, eg_in = 0.0f;
    if (!s->wall_old_tex || progress >= 1.0f) {
        spread_out = fw + fh + 64.0f;
        spread_in = fw + fh + 64.0f;
    } else {
        float p = progress < 0.0f ? 0.0f : progress;
        float half_span = fw * 0.5f + slant * fh * 0.5f + 4.0f;
        /* Outer split (0.00 -> 0.613): old theme parts to frosted blur (cubic-out) */
        float u_out = p / 0.613f;
        if (u_out > 1.0f) u_out = 1.0f;
        float inv_o = 1.0f - u_out;
        float e_out = 1.0f - inv_o * inv_o * inv_o;
        spread_out = half_span * e_out;
        if (spread_out > 1.0f && u_out < 0.995f) {
            float u2 = u_out * u_out;
            eg_out = 1.0f - u2 * u2;
        }
        /* Inner focus push (0.226 -> 1.00): sharp full-res widens from middle, pushing blur outward */
        float u_in = (p - 0.226f) / 0.774f;
        if (u_in < 0.0f) u_in = 0.0f;
        if (u_in > 1.0f) u_in = 1.0f;
        float e_in = u_in * u_in * (3.0f - 2.0f * u_in);
        spread_in = -feather + (half_span + 2.0f * feather) * e_in;
        if (u_in > 0.01f && u_in < 0.99f) eg_in = 4.0f * u_in * (1.0f - u_in);
    }
    gl.glUniform4f(s->wall_wipe_u_wipe, spread_out, slant, fw, fh);
    gl.glUniform4f(s->wall_wipe_u_focus, spread_in, eg_out, eg_in, inv_feather);

    gl.glBindBuffer(GL_ARRAY_BUFFER, s->wall_quad_vbo);
    gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->quad_ebo);
    gl.glEnableVertexAttribArray(0);
    gl.glEnableVertexAttribArray(1);
    gl.glDisableVertexAttribArray(2);
    gl.glDisableVertexAttribArray(3);
    gl.glDisableVertexAttribArray(4);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 16, (const void *)0);
    gl.glVertexAttribPointer(1, 2, GL_FLOAT, 0, 16, (const void *)8);
    gl.glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)0);
    gl.glActiveTexture(GL_TEXTURE0);

    return gl.eglSwapBuffers(w->display->egl, w->surface) ? 1 : 0;
}

void omarchy_gl_wall_finish_transition(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    Shared *s = w->shared;
    if ((s->wall_old_tex || s->wall_blur_tex) && make_current(w)) {
        if (s->wall_old_tex) gl.glDeleteTextures(1, &s->wall_old_tex);
        if (s->wall_blur_tex) gl.glDeleteTextures(1, &s->wall_blur_tex);
    }
    s->wall_old_tex = s->wall_old_w = s->wall_old_h = 0;
    s->wall_blur_tex = 0;
}

void omarchy_gl_wall_destroy_textures(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    Shared *s = w->shared;
    if (make_current(w)) {
        if (s->wall_cur_tex) gl.glDeleteTextures(1, &s->wall_cur_tex);
        if (s->wall_old_tex) gl.glDeleteTextures(1, &s->wall_old_tex);
        if (s->wall_stage_tex) gl.glDeleteTextures(1, &s->wall_stage_tex);
        if (s->wall_blur_tex) gl.glDeleteTextures(1, &s->wall_blur_tex);
    }
    s->wall_cur_tex = s->wall_old_tex = s->wall_stage_tex = s->wall_blur_tex = 0;
    s->wall_cur_w = s->wall_cur_h = s->wall_old_w = s->wall_old_h = s->wall_stage_w = s->wall_stage_h = 0;
}


/* -------------------------------------------------------------------------
 * Wave 13.5: Blood-Hex orb_wrap_optics Liquid Glass Rim GLES2 Overlay
 * SGX543MP4-safe GLSL ES 1.00: zero loops, no round()/copysign(), 1 varying.
 * ------------------------------------------------------------------------- */
static const char HEX_GLASS_VS[] =
    "#version 100\n"
    "precision highp float;\n"
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_local;\n"
    "uniform vec4 u_proj;\n"
    "varying highp vec2 v_local;\n"
    "void main() {\n"
    "    vec2 ndc = vec2((a_pos.x / max(u_proj.z, 1.0)) * 2.0 - 1.0, 1.0 - (a_pos.y / max(u_proj.w, 1.0)) * 2.0);\n"
    "    gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "    v_local = a_local;\n"
    "}\n";

static const char HEX_GLASS_FS[] =
    "#version 100\n"
    "precision highp float;\n"
    "uniform vec4 u_half;\n"
    "uniform vec4 u_state;\n"
    "uniform vec4 u_accent;\n"
    "uniform vec4 u_cyan;\n"
    "varying highp vec2 v_local;\n"
    "float rim_profile(float d, float c, float w) {\n"
    "    float t = (d - c) / max(w, 0.001);\n"
    "    return exp(-t * t);\n"
    "}\n"
    "vec2 orb_emitter(float s, float h, float perim) {\n"
    "    float d = s - perim * floor(s / perim + 0.5);\n"
    "    float ad = abs(d);\n"
    "    float flat_s = clamp(ad - 1.570796327, 0.0, 2.0 * h);\n"
    "    float ang = ad - flat_s;\n"
    "    float sgn = d >= 0.0 ? 1.0 : -1.0;\n"
    "    return vec2(h - flat_s + cos(ang), sin(ang) * sgn);\n"
    "}\n"
    "float dir_lobe(vec2 q, vec2 e, float w) {\n"
    "    vec2 d = q - e;\n"
    "    return exp(-dot(d, d) / (w * w));\n"
    "}\n"
    "void main() {\n"
    "    float z = u_half.z;\n"
    "    float R = max(min(u_half.x, u_half.y), 1.0);\n"
    "    float fh = max(u_half.x - R, 0.0);\n"
    "    vec2 pa = abs(v_local) - vec2(fh, 0.0);\n"
    "    float sdf = length(max(pa, vec2(0.0))) + min(max(pa.x, pa.y), 0.0) - R;\n"
    "    float aa = 1.0;\n"
    "    float cov = smoothstep(aa, -aa, sdf);\n"
    "    if (cov <= 0.001) discard;\n"
    "    float depth = max(0.0, -sdf);\n"
    "    vec2 q = v_local / R;\n"
    "    float h = fh / R;\n"
    "    float perim = 6.283185307 + 4.0 * h;\n"
    "    float dock = clamp(u_state.w, 0.0, 1.0);\n"
    "    float v = smoothstep(0.03, 0.92, clamp(u_state.y, 0.0, 1.0));\n"
    "    float syl = clamp(u_state.z, 0.0, 1.0);\n"
    "    float energy = 0.55 * v + 0.45 * syl;\n"
    "    float phase = u_state.x;\n"
    "    float a = phase - 6.283185307 * floor(phase / 6.283185307 + 0.5);\n"
    "    float s = a * (perim / 6.283185307);\n"
    "    float st = 0.44 + 0.13 * energy;\n"
    "    float w0 = 0.34 + 0.10 * energy;\n"
    "    float w1 = 0.48 + 0.13 * energy;\n"
    "    float w2 = 0.64 + 0.16 * energy;\n"
    "    float c0 = dir_lobe(q, orb_emitter(s, h, perim), w0);\n"
    "    float c1 = dir_lobe(q, orb_emitter(s - st, h, perim), w1);\n"
    "    float c2 = dir_lobe(q, orb_emitter(s - 2.0 * st, h, perim), w2);\n"
    "    float wrap_hot = 0.90 * c0;\n"
    "    float wrap_cool = 0.44 * c1 + 0.22 * c2;\n"
    "    float dx_from_cap = max(0.0, h - q.x);\n"
    "    float right_cap = smoothstep(h - 0.95, h + 0.95, q.x);\n"
    "    float right_apex = exp(-0.54 * q.y * q.y) * right_cap;\n"
    "    float cap_tail = exp(-dx_from_cap / (1.35 + 0.52 * energy));\n"
    "    float bar_tail = exp(-dx_from_cap / (2.35 + 0.75 * energy));\n"
    "    float dock_hot = 0.68 * right_apex + 0.30 * cap_tail;\n"
    "    float dock_cool = 0.52 * cap_tail + 0.16 * bar_tail;\n"
    "    float rim_hot = mix(wrap_hot, dock_hot, dock);\n"
    "    float rim_cool = mix(wrap_cool, dock_cool, dock);\n"
    "    float lip = rim_profile(depth, 0.75 * z, (0.45 + 0.10 * syl) * z + 0.65 * aa);\n"
    "    float bevel = rim_profile(depth, 1.55 * z, (0.95 + 0.24 * syl) * z + aa);\n"
    "    float window = 1.0 - smoothstep(2.40 * z, 3.60 * z, depth);\n"
    "    float band = (0.90 * lip + 0.40 * bevel) * window;\n"
    "    vec2 key_delta = q + vec2(h + 0.707107, 0.707107);\n"
    "    float key = exp(-1.24 * dot(key_delta, key_delta));\n"
    "    float spec = (0.04 + 0.24 * key) * lip;\n"
    "    float rim_k = mix(1.28, 0.98, dock);\n"
    "    float rim_amp = mix(0.32 + 0.60 * v + 0.55 * syl, 0.30 + 0.46 * v + 0.58 * syl, dock) * rim_k;\n"
    "    float hot = rim_hot * band * rim_amp;\n"
    "    float cool = rim_cool * band * rim_amp;\n"
    "    float depth_reach = (3.8 + 3.8 * cap_tail) + 1.9 * energy;\n"
    "    float wall_sheen = exp(-depth / (depth_reach * z));\n"
    "    float inner_focus = mix(0.35 * (c0 + 0.5 * c1), cap_tail * cap_tail, dock);\n"
    "    float inner_glow = (0.018 + 0.11 * v + 0.12 * syl) * wall_sheen * inner_focus * 0.55;\n"
    "    hot += 0.38 * inner_glow;\n"
    "    cool += 0.72 * inner_glow;\n"
    "    vec3 pearl = mix(vec3(1.0, 0.995, 0.99), u_accent.rgb, 0.38);\n"
    "    vec3 prism = mix(vec3(0.76, 0.90, 1.0), u_cyan.rgb, 0.58);\n"
    "    vec3 glint = vec3(0.97, 0.98, 1.0);\n"
    "    vec3 rgb = glint * spec + pearl * hot + prism * cool;\n"
    "    float peak_k = mix(0.68, 0.84, dock);\n"
    "    float power = spec + hot + cool;\n"
    "    float knee = power / peak_k;\n"
    "    float gain = smoothstep(-aa, 1.55 * aa, -sdf) * inversesqrt(1.0 + knee * knee);\n"
    "    float hair = 0.48 * (1.0 - smoothstep(0.0, 0.45 * z + aa, depth));\n"
    "    float opacity = clamp(power * gain, 0.0, 1.0);\n"
    "    float alpha = clamp(opacity + hair * (1.0 - opacity), 0.0, 1.0) * cov * u_half.w;\n"
    "    vec3 out_rgb = clamp(rgb * gain, 0.0, 1.0) * cov * u_half.w;\n"
    "    gl_FragColor = vec4(out_rgb, alpha);\n"
    "}\n";

static int ensure_hex_glass_program(Shared *s)
{
    if (s->hex_glass_prog && s->hex_glass_vbo) return 1;
    if (!gl.glCreateProgram || !gl.glCreateShader || !gl.glGenBuffers) return 0;
    GLuint vs = compile_shader(GL_VERTEX_SHADER, HEX_GLASS_VS);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, HEX_GLASS_FS);
    if (!vs || !fs) {
        if (vs) gl.glDeleteShader(vs);
        if (fs) gl.glDeleteShader(fs);
        return 0;
    }
    GLuint prog = gl.glCreateProgram();
    gl.glAttachShader(prog, vs);
    gl.glAttachShader(prog, fs);
    gl.glBindAttribLocation(prog, 0, "a_pos");
    gl.glBindAttribLocation(prog, 1, "a_local");
    gl.glLinkProgram(prog);
    gl.glDeleteShader(vs);
    gl.glDeleteShader(fs);
    int ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        gl.glGetProgramInfoLog(prog, (int)sizeof(log), NULL, log);
        fprintf(stderr, "omarchy theme reveal link failed: %s\n", log);
        gl.glDeleteProgram(prog);
        return 0;
    }
    GLuint vbo = 0;
    gl.glGenBuffers(1, &vbo);
    if (!vbo) { gl.glDeleteProgram(prog); return 0; }
    s->hex_glass_prog = prog;
    s->hex_glass_vbo = vbo;
    s->hex_u_proj = gl.glGetUniformLocation(prog, "u_proj");
    s->hex_u_half = gl.glGetUniformLocation(prog, "u_half");
    s->hex_u_state = gl.glGetUniformLocation(prog, "u_state");
    s->hex_u_accent = gl.glGetUniformLocation(prog, "u_accent");
    s->hex_u_cyan = gl.glGetUniformLocation(prog, "u_cyan");
    return 1;
}

static void draw_hex_glass_overlay(Window *w, Pose pose, const HexGlassCmd *hg)
{
    Shared *s = w->shared;
    if (!ensure_hex_glass_program(s)) return;
    float rw = hg->w * pose.scale;
    float rh = hg->h * pose.scale;
    if (rw <= 2.0f || rh <= 2.0f) return;
    float rx = hg->x * pose.scale + pose.dx;
    float ry = hg->y * pose.scale + pose.dy;
    float hx = rw * 0.5f, hy = rh * 0.5f;
    float min_side = rw < rh ? rw : rh;
    float z = min_side / 44.0f;
    if (z < 0.75f) z = 0.75f;
    if (z > 3.0f) z = 3.0f;
    float grow = 2.0f;
    float cx = rx + hx, cy = ry + hy;
    float verts[16] = {
        cx - hx - grow, cy - hy - grow, -hx - grow, -hy - grow,
        cx + hx + grow, cy - hy - grow,  hx + grow, -hy - grow,
        cx + hx + grow, cy + hy + grow,  hx + grow,  hy + grow,
        cx - hx - grow, cy + hy + grow, -hx - grow,  hy + grow,
    };
    if (pose.outer.enabled) {
        gl.glEnable(GL_SCISSOR_TEST);
        gl.glScissor(pose.outer.x, pose.outer.y, pose.outer.w, pose.outer.h);
    } else {
        gl.glDisable(GL_SCISSOR_TEST);
    }
    gl.glEnable(GL_BLEND);
    gl.glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl.glUseProgram(s->hex_glass_prog);
    gl.glUniform4f(s->hex_u_proj, 0.0f, 0.0f, hg->pw, hg->ph);
    gl.glUniform4f(s->hex_u_half, hx, hy, z, pose.alpha);
    gl.glUniform4f(s->hex_u_state, hg->phase, hg->voice, hg->pulse, hg->dock_t);
    gl.glUniform4f(s->hex_u_accent, hg->r, hg->g, hg->b, 1.0f);
    gl.glUniform4f(s->hex_u_cyan, hg->cr, hg->cg, hg->cb, 1.0f);
    gl.glBindBuffer(GL_ARRAY_BUFFER, s->hex_glass_vbo);
    gl.glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)sizeof(verts), verts, GL_STREAM_DRAW);
    gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->quad_ebo);
    gl.glEnableVertexAttribArray(0);
    gl.glEnableVertexAttribArray(1);
    gl.glDisableVertexAttribArray(2);
    gl.glDisableVertexAttribArray(3);
    gl.glDisableVertexAttribArray(4);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 16, (const void *)0);
    gl.glVertexAttribPointer(1, 2, GL_FLOAT, 0, 16, (const void *)8);
    gl.glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)0);
}

void omarchy_gl_draw_hex_glass(uint64_t win, float x, float y, float w, float h,
                               float phase, float voice, float pulse, float dock_t,
                               float r, float g, float b, float cr, float cg, float cb,
                               float pw, float ph)
{
    Window *window = PTR(win);
    if (!window || window->failed || w <= 0.0f || h <= 0.0f || pw <= 0.0f || ph <= 0.0f) return;
    Shared *s = window->shared;
    s->hex_glass = (HexGlassCmd){ x, y, w, h, phase, voice, pulse, dock_t, r, g, b, cr, cg, cb, pw, ph };
    s->hex_glass_active = 1;
}

/* -------------------------------------------------------------------------
 * Settings 420 ms radial theme-switch reveal at full native Retina resolution.
 *
 * Both snapshots are captured 1:1 at the surface size (2048x1472 on j2a) and
 * sampled GL_NEAREST at texel centres, so no label softens or pops at settle.
 * To hold 60 FPS on SGX543MP4 the present pass is split into three regions
 * that share bit-identical vertex rings (watertight, zero overlap):
 *   inner disk   0 .. r_in             1 fetch (u_new only)
 *   ring strip   r_in .. r_out (32 px) 2 fetches + radial mask + accent glow
 *   outer region r_out .. off-screen   1 fetch (u_old only)
 * The inner polygon is inscribed in r_in and the ring's outer polygon
 * circumscribes r_out, so every partially-blended pixel lands in the ring.
 * GLSL ES 1.00, branchless, no loops, 1-2 varyings.
 * ------------------------------------------------------------------------- */
#define REVEAL_SEGS 64
#define REVEAL_RING_HALF_PX 16.0f
#define REVEAL_V_CENTER 0
#define REVEAL_V_INNER 1
#define REVEAL_V_MID (1 + REVEAL_SEGS)
#define REVEAL_V_FAR (1 + 2 * REVEAL_SEGS)
#define REVEAL_V_QUAD (1 + 3 * REVEAL_SEGS)
#define REVEAL_V_COUNT (REVEAL_V_QUAD + 4)
#define REVEAL_I_DISK 0
#define REVEAL_I_RING (REVEAL_SEGS * 3)
#define REVEAL_I_OUTER (REVEAL_SEGS * 9)
#define REVEAL_I_QUAD (REVEAL_SEGS * 15)
#define REVEAL_I_COUNT (REVEAL_I_QUAD + 6)

/* Pixel-space vertices (top-left origin, y down) -> NDC + texture UV. */
static const char THEME_REVEAL_BLIT_VS[] =
    "#version 100\n"
    "precision highp float;\n"
    "attribute vec2 a_pix;\n"
    "uniform vec2 u_inv;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    v_uv = vec2(a_pix.x * u_inv.x, 1.0 - a_pix.y * u_inv.y);\n"
    "    gl_Position = vec4(v_uv * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char THEME_REVEAL_BLIT_FS[] =
    "#version 100\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define UVP highp\n"
    "#else\n"
    "#define UVP mediump\n"
    "#endif\n"
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "varying UVP vec2 v_uv;\n"
    "void main() {\n"
    "    gl_FragColor = vec4(texture2D(u_tex, v_uv).rgb, 1.0);\n"
    "}\n";

static const char THEME_REVEAL_VS[] =
    "#version 100\n"
    "precision highp float;\n"
    "attribute vec2 a_pix;\n"
    "uniform vec2 u_inv;\n"
    "uniform vec4 u_center;\n"
    "varying vec2 v_uv;\n"
    "varying vec2 v_delta;\n"
    "void main() {\n"
    "    v_uv = vec2(a_pix.x * u_inv.x, 1.0 - a_pix.y * u_inv.y);\n"
    "    v_delta = (a_pix - u_center.xy) * u_center.z;\n"
    "    gl_Position = vec4(v_uv * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char THEME_REVEAL_FS[] =
    "#version 100\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "#define UVP highp\n"
    "#else\n"
    "#define UVP mediump\n"
    "#endif\n"
    "precision mediump float;\n"
    "uniform sampler2D u_old;\n"
    "uniform sampler2D u_new;\n"
    "uniform UVP vec4 u_circle;\n"
    "uniform mediump vec4 u_ring;\n"
    "varying UVP vec2 v_uv;\n"
    "varying UVP vec2 v_delta;\n"
    "void main() {\n"
    "    UVP float r2 = dot(v_delta, v_delta);\n"
    "    float mask = clamp((u_circle.y - r2) * u_circle.z, 0.0, 1.0);\n"
    "    float edge = mask * (1.0 - mask) * 4.0;\n"
    "    vec3 c_old = texture2D(u_old, v_uv).rgb;\n"
    "    vec3 c_new = texture2D(u_new, v_uv).rgb;\n"
    "    gl_FragColor = vec4(mix(c_old, c_new, mask) + u_ring.rgb * (edge * u_ring.a), 1.0);\n"
    "}\n";

static GLuint link_theme_reveal_program(const char *vs_src, const char *fs_src)
{
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) gl.glDeleteShader(vs);
        if (fs) gl.glDeleteShader(fs);
        return 0;
    }
    GLuint prog = gl.glCreateProgram();
    if (!prog) { gl.glDeleteShader(vs); gl.glDeleteShader(fs); return 0; }
    gl.glAttachShader(prog, vs);
    gl.glAttachShader(prog, fs);
    gl.glBindAttribLocation(prog, 0, "a_pix");
    gl.glLinkProgram(prog);
    gl.glDeleteShader(vs);
    gl.glDeleteShader(fs);
    int ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        gl.glGetProgramInfoLog(prog, (int)sizeof(log), NULL, log);
        fprintf(stderr, "omarchy theme reveal link failed: %s\n", log);
        gl.glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

static int ensure_theme_reveal_program(Shared *s)
{
    if (s->reveal_prog && s->reveal_blit_prog && s->reveal_quad_vbo && s->reveal_mesh_ibo) return 1;
    if (!gl.glCreateShader || !gl.glCreateProgram || !gl.glGenBuffers) return 0;
    if (!s->reveal_prog) {
        GLuint prog = link_theme_reveal_program(THEME_REVEAL_VS, THEME_REVEAL_FS);
        if (!prog) return 0;
        s->reveal_prog = prog;
        s->reveal_u_old = gl.glGetUniformLocation(prog, "u_old");
        s->reveal_u_new = gl.glGetUniformLocation(prog, "u_new");
        s->reveal_u_size = gl.glGetUniformLocation(prog, "u_inv");
        s->reveal_u_center = gl.glGetUniformLocation(prog, "u_center");
        s->reveal_u_circle = gl.glGetUniformLocation(prog, "u_circle");
        s->reveal_u_ring = gl.glGetUniformLocation(prog, "u_ring");
    }
    if (!s->reveal_blit_prog) {
        GLuint prog = link_theme_reveal_program(THEME_REVEAL_BLIT_VS, THEME_REVEAL_BLIT_FS);
        if (!prog) return 0;
        s->reveal_blit_prog = prog;
        s->reveal_blit_u_tex = gl.glGetUniformLocation(prog, "u_tex");
        s->reveal_blit_u_inv = gl.glGetUniformLocation(prog, "u_inv");
    }
    if (!s->reveal_quad_vbo) {
        gl.glGenBuffers(1, &s->reveal_quad_vbo);
        if (!s->reveal_quad_vbo) return 0;
    }
    if (!s->reveal_mesh_ibo) {
        /* Static topology: disk fan, ring strip, outer strip, full-screen quad.
         * Ring closure wraps to vertex index 0 of each ring (exact shared verts). */
        uint16_t idx[REVEAL_I_COUNT];
        for (int i = 0; i < REVEAL_SEGS; ++i) {
            int j = (i + 1) % REVEAL_SEGS;
            uint16_t *d = idx + REVEAL_I_DISK + 3 * i;
            d[0] = REVEAL_V_CENTER;
            d[1] = (uint16_t)(REVEAL_V_INNER + i);
            d[2] = (uint16_t)(REVEAL_V_INNER + j);
            uint16_t *r = idx + REVEAL_I_RING + 6 * i;
            r[0] = (uint16_t)(REVEAL_V_INNER + i);
            r[1] = (uint16_t)(REVEAL_V_MID + i);
            r[2] = (uint16_t)(REVEAL_V_MID + j);
            r[3] = (uint16_t)(REVEAL_V_INNER + i);
            r[4] = (uint16_t)(REVEAL_V_MID + j);
            r[5] = (uint16_t)(REVEAL_V_INNER + j);
            uint16_t *o = idx + REVEAL_I_OUTER + 6 * i;
            o[0] = (uint16_t)(REVEAL_V_MID + i);
            o[1] = (uint16_t)(REVEAL_V_FAR + i);
            o[2] = (uint16_t)(REVEAL_V_FAR + j);
            o[3] = (uint16_t)(REVEAL_V_MID + i);
            o[4] = (uint16_t)(REVEAL_V_FAR + j);
            o[5] = (uint16_t)(REVEAL_V_MID + j);
        }
        uint16_t *q = idx + REVEAL_I_QUAD;
        q[0] = q[3] = REVEAL_V_QUAD;
        q[1] = REVEAL_V_QUAD + 1;
        q[2] = q[4] = REVEAL_V_QUAD + 2;
        q[5] = REVEAL_V_QUAD + 3;
        gl.glGenBuffers(1, &s->reveal_mesh_ibo);
        if (!s->reveal_mesh_ibo) return 0;
        gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->reveal_mesh_ibo);
        gl.glBufferData(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)sizeof(idx), idx, GL_STATIC_DRAW);
    }
    return 1;
}

static int reveal_debug_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) enabled = getenv("OMARCHY_REVEAL_DEBUG") != NULL;
    return enabled;
}

static uint64_t reveal_now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static int render_panel_to_reveal_tex(Window *w, GLuint *tex_out, uint32_t *tw_out,
                                      uint32_t *th_out, int upload,
                                      float br, float bg, float bb)
{
    uint64_t t0 = reveal_debug_enabled() ? reveal_now_ms() : 0;
    Shared *s = w->shared;
    if (!gl.glGenFramebuffers || !gl.glBindFramebuffer || !gl.glFramebufferTexture2D ||
        !gl.glCheckFramebufferStatus) {
        if (reveal_debug_enabled()) fprintf(stderr, "REVEAL fail: missing FBO funcs\n");
        return 0;
    }
    if (!w->width || !w->height || !w->buffers || !w->count || w->generation != generation) {
        if (reveal_debug_enabled()) fprintf(stderr, "REVEAL fail: no cached panel w=%u h=%u bufs=%p cnt=%zu\n", w->width, w->height, (void*)w->buffers, w->count);
        return 0;
    }
    if (!w->buffers->ids[w->buffers->slot * 2] || !w->buffers->ids[w->buffers->slot * 2 + 1]) return 0;

    /* Full native surface resolution (2048x1472 on 2x Retina, ~12 MB each):
     * sampled 1:1 GL_NEAREST during the sweep, so text never softens or pops. */
    uint32_t tw = w->width;
    uint32_t th = w->height;

    if (!s->reveal_fbo) gl.glGenFramebuffers(1, &s->reveal_fbo);
    if (!s->reveal_fbo) return 0;

    if (!*tex_out) gl.glGenTextures(1, tex_out);
    if (!*tex_out) return 0;

    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, 0);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, *tex_out);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (*tw_out != tw || *th_out != th) {
        while (gl.glGetError() != 0) {}
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (int)tw, (int)th,
                        0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        GLenum err = gl.glGetError();
        if (err != 0) {
            if (reveal_debug_enabled()) fprintf(stderr, "REVEAL fail: glTexImage2D(%ux%u) err=0x%x\n", tw, th, err);
            gl.glDeleteTextures(1, tex_out);
            *tex_out = 0;
            *tw_out = *th_out = 0;
            return 0;
        }
        *tw_out = tw;
        *th_out = th;
    }
    /* Unbind target texture from TEXTURE0 before attaching to FBO (zero feedback loop). */
    gl.glBindTexture(GL_TEXTURE_2D, 0);

    gl.glBindFramebuffer(GL_FRAMEBUFFER, s->reveal_fbo);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex_out, 0);
    GLenum fb_st = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (fb_st != GL_FRAMEBUFFER_COMPLETE) {
        if (reveal_debug_enabled()) fprintf(stderr, "REVEAL fail: FBO incomplete 0x%x (%ux%u)\n", fb_st, tw, th);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 0;
    }

    gl.glViewport(0, 0, (int)tw, (int)th);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDisable(GL_CULL_FACE);
    gl.glColorMask(1, 1, 1, 1);
    gl.glClearColor(br, bg, bb, 1.0f);
    gl.glClear(GL_COLOR_BUFFER_BIT);

    int ok = replay_scaled(w, (Pose){0.0f, 0.0f, 1.0f, 1.0f, {0}}, 1, upload, 1.0f, 1.0f);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glViewport(0, 0, (int)w->width, (int)w->height);
    if (ok) s->reveal_owner = w;
    if (reveal_debug_enabled()) {
        fprintf(stderr, "REVEAL capture_%s ok=%d tex=%u fbo=%ux%u win=%ux%u draws=%zu dt=%llums\n",
                upload ? "new" : "old", ok, *tex_out, tw, th, w->width, w->height, w->count,
                (unsigned long long)(reveal_now_ms() - t0));
    }
    return ok;
}

int32_t omarchy_gl_theme_reveal_capture_old(uint64_t win, float br, float bg, float bb)
{
    Window *w = PTR(win);
    if (!w || !w->width || !w->height || !make_current(w)) return 0;
    Shared *s = w->shared;
    if (!ensure_theme_reveal_program(s)) return 0;
    /* Rapid theme click mid-reveal: promote the in-flight target snapshot to old
     * in O(1); the freed old texture is deleted so at most two stay resident. */
    if (s->reveal_new_tex) {
        if (s->reveal_old_tex) gl.glDeleteTextures(1, &s->reveal_old_tex);
        s->reveal_old_tex = s->reveal_new_tex;
        s->reveal_old_w = s->reveal_new_w;
        s->reveal_old_h = s->reveal_new_h;
        s->reveal_new_tex = 0;
        s->reveal_new_w = s->reveal_new_h = 0;
        s->reveal_owner = w;
        return 1;
    }
    return render_panel_to_reveal_tex(w, &s->reveal_old_tex, &s->reveal_old_w, &s->reveal_old_h, 0, br, bg, bb);
}

int32_t omarchy_gl_theme_reveal_capture_new(uint64_t win, float br, float bg, float bb)
{
    Window *w = PTR(win);
    if (!w || w != current || w->failed) return 0;
    Shared *s = w->shared;
    if (!s->reveal_old_tex || !ensure_theme_reveal_program(s)) return 0;
    if (!commit_panel_capture(w)) return 0;
    return render_panel_to_reveal_tex(w, &s->reveal_new_tex, &s->reveal_new_w, &s->reveal_new_h, 1, br, bg, bb);
}

static void reveal_bind_tex(GLenum unit, GLuint tex, uint32_t tw, uint32_t th, const Window *w)
{
    int filter = (tw == w->width && th == w->height) ? GL_NEAREST : GL_LINEAR;
    gl.glActiveTexture(unit);
    gl.glBindTexture(GL_TEXTURE_2D, tex);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
}

static void reveal_draw_blit(Shared *s, GLuint tex, uint32_t tw, uint32_t th, const Window *w,
                             float inv_w, float inv_h, int first, int count)
{
    gl.glUseProgram(s->reveal_blit_prog);
    reveal_bind_tex(GL_TEXTURE0, tex, tw, th, w);
    gl.glUniform1i(s->reveal_blit_u_tex, 0);
    gl.glUniform2f(s->reveal_blit_u_inv, inv_w, inv_h);
    gl.glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT,
                      (const void *)(uintptr_t)(first * (int)sizeof(uint16_t)));
}

int32_t omarchy_gl_theme_reveal_present(uint64_t win, float cx, float cy, float progress,
                                        float ar, float ag, float ab)
{
    Window *w = PTR(win);
    if (!w || !w->width || !w->height || !make_current(w)) return 0;
    Shared *s = w->shared;
    if (!s->reveal_old_tex || !s->reveal_new_tex || !ensure_theme_reveal_program(s)) return 0;

    float fw = (float)w->width, fh = (float)w->height;
    if (!(cx >= 0.0f)) cx = 0.0f; else if (cx > fw) cx = fw;
    if (!(cy >= 0.0f)) cy = 0.0f; else if (cy > fh) cy = fh;
    float p = progress > 0.0f ? (progress < 1.0f ? progress : 1.0f) : 0.0f;

    float dx_max = cx > fw - cx ? cx : fw - cx;
    float dy_max = cy > fh - cy ? cy : fh - cy;
    float d_max = hypotf(dx_max, dy_max);          /* farthest on-screen pixel */
    float max_r = d_max * 1.04f;
    if (max_r < 1.0f) max_r = 1.0f;
    float inv_max_r = 1.0f / max_r;
    float radius = max_r * p;
    float r_in = radius - REVEAL_RING_HALF_PX;
    if (r_in < 0.5f) r_in = 0.0f;
    float r_out = radius + REVEAL_RING_HALF_PX;

    /* 0 = old only, 1 = new only, 2 = inner + ring + outer. */
    int mode = 2;
    if (p <= 0.0f) mode = 0;
    else if (p >= 1.0f || r_in >= d_max) mode = 1;

    float inv_w = 1.0f / fw, inv_h = 1.0f / fh;
    float verts[REVEAL_V_COUNT * 2];
    verts[2 * REVEAL_V_QUAD + 0] = 0.0f; verts[2 * REVEAL_V_QUAD + 1] = 0.0f;
    verts[2 * REVEAL_V_QUAD + 2] = fw;   verts[2 * REVEAL_V_QUAD + 3] = 0.0f;
    verts[2 * REVEAL_V_QUAD + 4] = fw;   verts[2 * REVEAL_V_QUAD + 5] = fh;
    verts[2 * REVEAL_V_QUAD + 6] = 0.0f; verts[2 * REVEAL_V_QUAD + 7] = fh;
    int draw_disk = 0, draw_outer = 0;
    if (mode == 2) {
        /* Circumscribe r_out so the ring strip contains every pixel with mask < 1
         * and the far polygon's inscribed radius clears every screen corner. */
        float inv_cos = 1.0f / cosf(3.14159265f / (float)REVEAL_SEGS);
        float r_mid = r_out * inv_cos;
        float r_far = (d_max + 2.0f) * inv_cos;
        draw_disk = r_in > 0.0f;
        draw_outer = r_mid < r_far;
        verts[0] = cx;
        verts[1] = cy;
        for (int i = 0; i < REVEAL_SEGS; ++i) {
            float a = (float)i * (6.28318531f / (float)REVEAL_SEGS);
            float ca = cosf(a), sa = sinf(a);
            float *vi = verts + 2 * (REVEAL_V_INNER + i);
            float *vm = verts + 2 * (REVEAL_V_MID + i);
            float *vf = verts + 2 * (REVEAL_V_FAR + i);
            vi[0] = cx + ca * r_in;  vi[1] = cy + sa * r_in;
            vm[0] = cx + ca * r_mid; vm[1] = cy + sa * r_mid;
            vf[0] = cx + ca * r_far; vf[1] = cy + sa * r_far;
        }
    } else {
        memset(verts, 0, sizeof(float) * 2 * REVEAL_V_QUAD);
    }

    if (gl.glBindFramebuffer) gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.glViewport(0, 0, (int)w->width, (int)w->height);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glDisable(GL_BLEND);
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDisable(GL_CULL_FACE);
    gl.glColorMask(1, 1, 1, 1);
    /* Not for coverage (the three regions tile the screen exactly): on a TBDR a
     * start-of-frame clear is free and tells the SGX driver not to reload the
     * previous 12 MB back buffer into tile memory before rasterising. */
    gl.glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.glClear(GL_COLOR_BUFFER_BIT);

    gl.glBindBuffer(GL_ARRAY_BUFFER, s->reveal_quad_vbo);
    gl.glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)sizeof(verts), verts, GL_STREAM_DRAW);
    gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->reveal_mesh_ibo);
    gl.glEnableVertexAttribArray(0);
    gl.glDisableVertexAttribArray(1);
    gl.glDisableVertexAttribArray(2);
    gl.glDisableVertexAttribArray(3);
    gl.glDisableVertexAttribArray(4);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, 0, 8, (const void *)0);

    if (mode == 0) {
        reveal_draw_blit(s, s->reveal_old_tex, s->reveal_old_w, s->reveal_old_h, w, inv_w, inv_h, REVEAL_I_QUAD, 6);
    } else if (mode == 1) {
        reveal_draw_blit(s, s->reveal_new_tex, s->reveal_new_w, s->reveal_new_h, w, inv_w, inv_h, REVEAL_I_QUAD, 6);
    } else {
        if (draw_disk)
            reveal_draw_blit(s, s->reveal_new_tex, s->reveal_new_w, s->reveal_new_h, w, inv_w, inv_h,
                             REVEAL_I_DISK, REVEAL_SEGS * 3);
        if (draw_outer)
            reveal_draw_blit(s, s->reveal_old_tex, s->reveal_old_w, s->reveal_old_h, w, inv_w, inv_h,
                             REVEAL_I_OUTER, REVEAL_SEGS * 6);

        float r_in_n = r_in * inv_max_r, r_out_n = r_out * inv_max_r;
        float r_in2 = r_in_n * r_in_n, r_out2 = r_out_n * r_out_n;
        float band = r_out2 - r_in2;
        if (band < 1e-6f) band = 1e-6f;
        float ring_alpha = sinf(p * 3.14159265f) * 0.26f;
        gl.glUseProgram(s->reveal_prog);
        reveal_bind_tex(GL_TEXTURE0, s->reveal_old_tex, s->reveal_old_w, s->reveal_old_h, w);
        gl.glUniform1i(s->reveal_u_old, 0);
        reveal_bind_tex(GL_TEXTURE1, s->reveal_new_tex, s->reveal_new_w, s->reveal_new_h, w);
        gl.glUniform1i(s->reveal_u_new, 1);
        gl.glUniform2f(s->reveal_u_size, inv_w, inv_h);
        gl.glUniform4f(s->reveal_u_center, cx, cy, inv_max_r, 0.0f);
        gl.glUniform4f(s->reveal_u_circle, r_in2, r_out2, 1.0f / band, 0.0f);
        gl.glUniform4f(s->reveal_u_ring, 0.45f + 0.55f * ar, 0.45f + 0.55f * ag, 0.45f + 0.55f * ab, ring_alpha);
        gl.glDrawElements(GL_TRIANGLES, REVEAL_SEGS * 6, GL_UNSIGNED_SHORT,
                          (const void *)(uintptr_t)(REVEAL_I_RING * (int)sizeof(uint16_t)));
        gl.glActiveTexture(GL_TEXTURE1);
        gl.glBindTexture(GL_TEXTURE_2D, 0);
    }
    gl.glActiveTexture(GL_TEXTURE0);
    /* Restore the shared quad index buffer the panel replay path expects. */
    gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->quad_ebo);

    uint64_t t0 = reveal_debug_enabled() ? reveal_now_ms() : 0;
    int swapped = gl.eglSwapBuffers(w->display->egl, w->surface) ? 1 : 0;
    if (reveal_debug_enabled()) {
        fprintf(stderr, "REVEAL present t=%llu p=%.3f mode=%d r=%.1f/%.1f/%.1f c=(%.0f,%.0f) win=%ux%u swap=%d dt=%llums\n",
                (unsigned long long)t0, p, mode, r_in, r_out, d_max, cx, cy, w->width, w->height, swapped,
                (unsigned long long)(reveal_now_ms() - t0));
    }
    return swapped;
}

void omarchy_gl_theme_reveal_finish(uint64_t win)
{
    Window *w = PTR(win);
    if (!w) return;
    Shared *s = w->shared;
    if ((s->reveal_old_tex || s->reveal_new_tex || s->reveal_fbo) && make_current(w)) {
        if (s->reveal_old_tex) gl.glDeleteTextures(1, &s->reveal_old_tex);
        if (s->reveal_new_tex) gl.glDeleteTextures(1, &s->reveal_new_tex);
        if (s->reveal_fbo && gl.glDeleteFramebuffers) gl.glDeleteFramebuffers(1, &s->reveal_fbo);
    }
    s->reveal_old_tex = s->reveal_new_tex = s->reveal_fbo = 0;
    s->reveal_old_w = s->reveal_old_h = s->reveal_new_w = s->reveal_new_h = 0;
    s->reveal_owner = NULL;
}

#include "gles2_verify.h"

// Headless --self-test. Interpose only while no GL backend is loaded.
// Programs and textures stand in for an already-warm context. Everything
// from begin_frame through expansion, ring upload and replay runs normally.
static struct {
    int transparent, opaque, translated, deck, arrays, elements, draws, polls, scissors, full, damage, allocs, regions;
    GLuint vbo, ibo, texture;
    int wall_live, filters, clamps, binds, wall, uploads, blend, program, panel, deleted, host, unbinds, drops;
    float dx, dy, scale, alpha;
    Clip box;
    uintptr_t vertex[5], index[5];
    int thumb_gen, thumb_deleted, thumb_draws, thumb_mask;
    int clipped, clip_mask, invalid;
} trace;

static void trace_gen(int n, GLuint *id)
{
    for (int i = 0; i < n; ++i) id[i] = 10 + i;
}
static void trace_program(GLuint id) { trace.program = id; }
static void trace_param(GLenum target, GLenum param, int value) {
    (void)target;
    if (!trace.wall) return;
    if ((param == GL_TEXTURE_MIN_FILTER || param == GL_TEXTURE_MAG_FILTER) && value == GL_NEAREST)
        trace.filters |= param == GL_TEXTURE_MIN_FILTER ? 1 : 2;
    if ((param == GL_TEXTURE_WRAP_S || param == GL_TEXTURE_WRAP_T) && value == GL_CLAMP_TO_EDGE)
        trace.clamps |= param == GL_TEXTURE_WRAP_S ? 1 : 2;
}
static void trace_store(GLenum key, int value) { (void)key; (void)value; }
static void trace_image(GLenum target, int level, int format, int w, int h, int border,
                        GLenum type, GLenum element, const void *data)
{
    (void)target; (void)level; (void)border;
    if (trace.host) return;
    if (trace.wall) {
        static const uint8_t expected[] = {3,2,1,255, 6,5,4,255};
        if (trace.texture != 10 || w*h != 2 || !data || format != GL_RGBA ||
            type != GL_RGBA || element != GL_UNSIGNED_BYTE || memcmp(data,expected,8)) trace.invalid = 1;
        ++trace.uploads;
        return;
    }
    if (w != 1024 || h != 1024 || data || format != GL_RGBA) trace.invalid = 1;
    ++trace.allocs;
}
static void trace_region(GLenum target, int level, int x, int y, int w, int h,
                         GLenum type, GLenum element, const void *data)
{
    (void)target; (void)level; (void)x; (void)y; (void)element;
    if (trace.host) return;
    // 112 px icons carry a transparent one-texel gutter unless they touch the edge.
    if ((w != 112 && w != 113) || (h != 112 && h != 113) || !data || type != GL_RGBA) trace.invalid = 1;
    else if (w == 113 || h == 113) {
        const uint8_t *px = data;
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col)
                if ((col >= 112 || row >= 112) && memcmp(px + ((size_t)row * w + col) * 4, "\0\0\0\0", 4)) trace.invalid = 1;
    }
    ++trace.regions;
}
static void trace_view(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
static void trace_mask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { (void)r; (void)g; (void)b; (void)a; }
static void trace_color(float r, float g, float b, float a) {
    (void)r; (void)g; (void)b;
    if (a == 0.f) ++trace.transparent;
    if (a == 1.f) ++trace.opaque;
}
static void trace_uint(unsigned value) { (void)value; }
static void trace_projection(int loc, float x, float y, float w, float h) { (void)loc; (void)x; (void)y; (void)w; (void)h; }
static void trace_offset(int loc, float x, float y)
{
    if (loc != 2) trace.invalid = 1;
    trace.dx = x;
    trace.dy = y;
}
static void trace_float(int loc, float x)
{
    if (loc == 3) trace.scale = x;
    else if (loc == 4) trace.alpha = x;
    else trace.invalid = 1;
}
static void trace_delete(int n, const GLuint *ids)
{
    if (n != RING_SIZE * 2 || ids[0] != 10 || ids[1] != 11) trace.invalid = 1;
    trace.deleted += n;
}
static void trace_sampler(int loc, int unit) { (void)loc; (void)unit; }
static GLenum trace_error(void) { ++trace.polls; return 0; }
static void trace_enable(GLenum what) { if (what == GL_SCISSOR_TEST) trace.clipped = 1; if (what == GL_BLEND) trace.blend = 1; }
static void trace_disable(GLenum what) { if (what == GL_SCISSOR_TEST) trace.clipped = 0; if (what == GL_BLEND) trace.blend = 0; }
static void trace_scissor(int x, int y, int w, int h)
{
    trace.box = (Clip){1,x,y,w,h};
    if (trace.panel || trace.host) return;
    if (x != 3 || y != 7 || w != 20 || h != 30) trace.invalid = 1;
    ++trace.scissors;
}
static void trace_bind(GLenum target, GLuint id)
{
    if (target == GL_ARRAY_BUFFER) trace.vbo = id;
    if (target == GL_ELEMENT_ARRAY_BUFFER) trace.ibo = id;
    if (target == GL_TEXTURE_2D) trace.texture = id;
}
static void trace_data(GLenum target, ptrdiff_t bytes, const void *src, GLenum usage)
{
    if (trace.host) { if (target == GL_ARRAY_BUFFER) ++trace.arrays; return; }
    if (trace.panel) {
        if (target == GL_ARRAY_BUFFER) {
            ++trace.arrays;
            if (bytes != 6*24 + 4*(56+32) || !src) trace.invalid = 1;
        } else {
            ++trace.elements;
            if (bytes != 12 || !src) trace.invalid = 1;
        }
        return;
    }
    if (usage == GL_STATIC_DRAW) {
        if (target != GL_ELEMENT_ARRAY_BUFFER || !src || bytes != MAX_QUADS * 6 * sizeof(uint16_t))
            trace.invalid = 1;
        ++trace.elements;
        return;
    }
    if (usage != GL_STREAM_DRAW || !src || trace.draws) trace.invalid = 1;
    if (target == GL_ARRAY_BUFFER) {
        ++trace.arrays;
        if (bytes != (trace.wall ? 4 * (2 * 40 + 72 + 32) : 2 * 3 * 24 + 4 * (72 + 32 + 56))) trace.invalid = 1;
    } else {
        ++trace.elements;
        if (bytes != 12) trace.invalid = 1;
    }
}
static void trace_attribute(GLuint index, int n, GLenum type, GLboolean norm, int stride, const void *offset)
{
    (void)n; (void)type; (void)norm; (void)stride;
    if (trace.panel || trace.host) return;
    if (trace.draws >= 5) trace.invalid = 1;
    else if (!index) trace.vertex[trace.draws] = (uintptr_t)offset;
}
static void trace_draw(GLenum mode, int count, GLenum type, const void *offset)
{
    int i = trace.draws++;
    if (trace.host) {
        if (trace.dy > 0 && !trace.dx && trace.alpha == 1 && trace.scale == 1) ++trace.translated;
        if (trace.program == OPAQUE+1 && !trace.blend) ++trace.deck;
        if (trace.texture > 100 && (trace.program == TEXTURED_FLAT+1 || trace.program == TEXTURED_RGBA+1)) {
            ++trace.thumb_draws;
            trace.thumb_mask |= trace.program == TEXTURED_FLAT+1 ? 1 : 2;
            if (!trace.clipped || count != 6) trace.invalid = 1;
        }
        return;
    }
    if (trace.panel) {
        const int shader[] = {OPAQUE,OPAQUE,ROUNDED_FILL,TEXTURED_FLAT};
        int k = i % 4;
        if (trace.program != shader[k]+1 || trace.blend != (k != 0 || i >= 4) ||
            !trace.clipped || trace.vbo != 10 || trace.ibo != (k < 2 ? 11u : 7u) ||
            trace.dx != (i < 4 ? 0 : 4) || trace.dy != (i < 4 ? 0 : -12) ||
            trace.scale != (i < 4 ? 1.f : .5f) || trace.alpha != (i < 4 ? 1.f : .25f))
            trace.invalid = 1;
        if (k == 2 && i >= 4) {
            // Canonical [10,50) x [20,60) in GL, transformed and intersected.
            Clip expected = {1,12,86,17,14};
            if (memcmp(&trace.box,&expected,sizeof(expected))) trace.invalid = 1;
        }
        return;
    }
    if (trace.scale != 1.f || trace.alpha != 1.f || trace.dx || trace.dy) trace.invalid = 1;
    if (trace.wall) {
        if (i > 2 || trace.blend != (i != 0) || count != (i ? 6 : 12) ||
            (i == 0 && (trace.texture != 10 || trace.program != TEXTURED_WALL+1)) ||
            (i == 2 && trace.texture != 8)) trace.invalid = 1;
        return;
    }
    if (i >= 5) { trace.invalid = 1; return; }
    trace.index[i] = (uintptr_t)offset;
    if (trace.clipped) trace.clip_mask |= 1 << i;
    if (mode != GL_TRIANGLES || type != GL_UNSIGNED_SHORT ||
        count != (i == 0 || i == 4 ? 3 : 6) ||
        ((i == 0 || i == 4) ? trace.ibo != trace.vbo + 3 : trace.ibo != 7) ||
        (i == 2 && trace.texture != 8) || (i == 3 && trace.texture != 9)) trace.invalid = 1;
}
static EGLBoolean trace_full(void *d, void *surface) { (void)d; (void)surface; ++trace.full; return 1; }
static EGLBoolean trace_damage(void *d, void *surface, const int *rects, int count)
{
    (void)d; (void)surface;
    ++trace.damage;
    if (count != 1 || rects[3] != 30) trace.invalid = 1;
    return 1;
}

// Synthetic handles distinguish in-place resizes from fallback swapchain recreations.
static struct {
    int step, width, height, in_place;
    int unbinds, destroy_surfaces, destroy_windows;
    char old_win, old_surface, new_win, new_surface;
    void *expected_win;
    Window *owner;
} resize_trace;

static void trace_resize_window(void *win, int width, int height, int dx, int dy)
{
    if (trace.host) { trace.invalid = 1; return; }
    if (win != resize_trace.expected_win || width != resize_trace.width ||
        height != resize_trace.height || dx != 0 || dy != 0) trace.invalid = 1;
    resize_trace.in_place++;
}

static EGLBoolean trace_current(void *d, void *draw, void *read, void *context)
{
    Window *w = resize_trace.owner;
    if (d != w->display->egl || read != draw) trace.invalid = 1;
    if (!context) {
        if (resize_trace.step != 0 || draw || current != w) trace.invalid = 1;
        resize_trace.unbinds++;
        resize_trace.step = 1;
    } else {
        if (resize_trace.step != 5 || draw != &resize_trace.new_surface ||
            context != w->shared->context || current == w) trace.invalid = 1;
        resize_trace.step = 6;
    }
    return 1;
}

static EGLBoolean trace_destroy_surface(void *d, void *surface)
{
    if (resize_trace.step > 1 || current == resize_trace.owner ||
        d != resize_trace.owner->display->egl || surface != &resize_trace.old_surface) trace.invalid = 1;
    resize_trace.destroy_surfaces++;
    resize_trace.step = 2;
    return 1;
}

static void trace_destroy_window(void *win)
{
    if (resize_trace.step > 2 || win != &resize_trace.old_win) trace.invalid = 1;
    resize_trace.destroy_windows++;
    resize_trace.step = 3;
}

static void *trace_create_window(void *surface, int width, int height)
{
    if (resize_trace.step > 3 || surface != &resize_trace ||
        width != resize_trace.width || height != resize_trace.height) trace.invalid = 1;
    resize_trace.step = 4;
    return &resize_trace.new_win;
}

static void *trace_create_surface(void *d, void *config, void *win, const int *attrs)
{
    Window *w = resize_trace.owner;
    if (resize_trace.step != 4 || d != w->display->egl || config != w->shared->config ||
        win != &resize_trace.new_win || attrs) trace.invalid = 1;
    resize_trace.step = 5;
    return &resize_trace.new_surface;
}

static EGLBoolean trace_interval(void *d, int interval)
{
    if (resize_trace.step != 6 || current != resize_trace.owner ||
        d != resize_trace.owner->display->egl || interval != 0) trace.invalid = 1;
    resize_trace.step = 7;
    return 1;
}

static int trace_resize_inplace(Window *w, int width, int height)
{
    Window *prev = current;
    memset(&resize_trace, 0, sizeof(resize_trace));
    resize_trace.owner = w;
    resize_trace.expected_win = &resize_trace.old_win;
    resize_trace.width = width;
    resize_trace.height = height;
    w->wl_surface = &resize_trace;
    w->window = &resize_trace.old_win;
    w->surface = &resize_trace.old_surface;
    Shared *shared = w->shared;
    Shared before;
    memcpy(&before, shared, sizeof(before));
    return omarchy_gl_resize_window(HANDLE(w), width, height) &&
           resize_trace.in_place == 1 && resize_trace.step == 0 &&
           !resize_trace.unbinds && !resize_trace.destroy_surfaces && !resize_trace.destroy_windows &&
           current == prev && w->window == &resize_trace.old_win &&
           w->surface == &resize_trace.old_surface &&
           w->width == (uint32_t)width && w->height == (uint32_t)height &&
           !w->cached && !w->count &&
           shared == w->shared && !memcmp(&before, shared, sizeof(before)) && !trace.invalid;
}

static int trace_resize_fallback(Window *w, int has_win, int has_surface, int width, int height)
{
    int was_current = current == w;
    memset(&resize_trace, 0, sizeof(resize_trace));
    resize_trace.owner = w;
    resize_trace.width = width;
    resize_trace.height = height;
    w->wl_surface = &resize_trace;
    w->window = has_win ? &resize_trace.old_win : NULL;
    w->surface = has_surface ? &resize_trace.old_surface : NULL;
    Shared *shared = w->shared;
    Shared before;
    memcpy(&before, shared, sizeof(before));
    return omarchy_gl_resize_window(HANDLE(w), width, height) &&
           resize_trace.in_place == 0 && resize_trace.step == 7 &&
           resize_trace.unbinds == was_current &&
           resize_trace.destroy_surfaces == has_surface &&
           resize_trace.destroy_windows == has_win &&
           current == w && w->window == &resize_trace.new_win &&
           w->surface == &resize_trace.new_surface &&
           w->width == (uint32_t)width && w->height == (uint32_t)height &&
           shared == w->shared && !memcmp(&before, shared, sizeof(before)) && !trace.invalid;
}

int32_t omarchy_gl_verify_buffers(void)
{
    const char *name = "egl_wayland_max_buffers", *key = "OMARCHY_SHELL_EGL_MAX_BUFFERS";
    char *old = getenv(name) ? strdup(getenv(name)) : NULL;
    char *override = getenv(key) ? strdup(getenv(key)) : NULL;
    int ok = !setenv(name, "3", 1) && !unsetenv(key);
    omarchy_gl_configure_egl_buffers();
    ok = ok && !strcmp(getenv(name),"2") && !setenv(key,"3",1);
    omarchy_gl_configure_egl_buffers();
    ok = ok && !strcmp(getenv(name),"3") && !setenv(key,"",1);
    omarchy_gl_configure_egl_buffers();
    ok = ok && !strcmp(getenv(name),"2");
    if (old) setenv(name, old, 1); else unsetenv(name);
    if (override) setenv(key, override, 1); else unsetenv(key);
    free(old);
    free(override);
    return ok;
}

static int verify_panel_replay(Window *w)
{
    uint64_t win = HANDLE(w);
    OpaqueVert v[3] = {{0}};
    uint16_t idx[3] = {0,1,2};
    memset(&trace, 0, sizeof(trace));
    trace.panel = 1;
    if (!omarchy_gl_begin_frame(win,128,128,0,0,0,0)) return 0;
    omarchy_gl_draw_opaque(win,v,3,idx,3,128,128);
    omarchy_gl_draw_flat_blend(win,v,3,idx,3,128,128);
    omarchy_gl_set_scissor(win,10,20,40,40);
    omarchy_gl_draw_rounded_fill(win,&(RoundedQuad){.radius=4},1,128,128);
    omarchy_gl_clear_scissor(win);
    omarchy_gl_draw_tex_flat(win,&(RgbaQuad){0},1,128,128);
    int ok = omarchy_gl_present_panel(win,1,0,0,1,1,0,0,128,128);
    // A different surface can overwrite all the shared recording storage.
    memset(w->shared->draws,0,w->shared->count*sizeof(Draw));
    for (int i = 0; i < 12 && ok; ++i)
        ok = omarchy_gl_begin_frame(win,128,128,0,0,0,0) &&
             omarchy_gl_present_panel(win,0,4,-12,.5f,.25f,12,80,40,20);
    release_snapshot(w);
    return ok && !trace.invalid && trace.arrays == 1 && trace.elements == 1 &&
           trace.draws == 52 && trace.full == 13 && !w->shared->count && trace.deleted == RING_SIZE * 2;
}

static void trace_tex_gen(int n, GLuint *ids)
{
    if (trace.wall) trace.wall_live += n;
    if (!trace.host) { trace_gen(n, ids); return; }
    for (int i = 0; i < n; ++i) ids[i] = 100 + ++trace.thumb_gen;
}
static void trace_tex_delete(int n, const GLuint *ids)
{
    for (int i = 0; i < n; ++i) {
        if (trace.wall && ids[i] == 10) { --trace.wall_live; continue; }
        if (ids[i] <= 100) trace.invalid = 1;
        ++trace.thumb_deleted;
    }
}
static void trace_gen_fb(int n, GLuint *ids)
{
    for (int i = 0; i < n; ++i) ids[i] = 50 + (GLuint)i;
}
static void trace_del_fb(int n, const GLuint *ids) { (void)n; (void)ids; }
static void trace_bind_fb(GLenum target, GLuint id) { (void)target; (void)id; }
static void trace_fb_tex2d(GLenum target, GLenum att, GLenum textarget, GLuint tex, int level)
{
    (void)target; (void)att; (void)textarget; (void)tex; (void)level;
}
static GLenum trace_check_fb(GLenum target) { (void)target; return GL_FRAMEBUFFER_COMPLETE; }
static void install_trace(void)
{
    gl = (Graphics){
        .glTexParameteri = trace_param, .glPixelStorei = trace_store, .glActiveTexture = trace_uint,
        .glTexImage2D = trace_image, .glTexSubImage2D = trace_region,
        .glGenFramebuffers = trace_gen_fb, .glDeleteFramebuffers = trace_del_fb,
        .glBindFramebuffer = trace_bind_fb, .glFramebufferTexture2D = trace_fb_tex2d,
        .glCheckFramebufferStatus = trace_check_fb,
        .glGetError = trace_error, .glViewport = trace_view, .glColorMask = trace_mask,
        .glClearColor = trace_color, .glClear = trace_uint, .glEnable = trace_enable,
        .glDisable = trace_disable, .glScissor = trace_scissor, .glUseProgram = trace_program, .glGenTextures = trace_tex_gen, .glDeleteTextures = trace_tex_delete,
        .glGenBuffers = trace_gen, .glDeleteBuffers = trace_delete, .glBindBuffer = trace_bind, .glBufferData = trace_data, .glBindTexture = trace_bind,
        .glUniform4f = trace_projection, .glUniform2f = trace_offset, .glUniform1f = trace_float, .glUniform1i = trace_sampler,
        .glVertexAttribPointer = trace_attribute, .glDrawElements = trace_draw,
        .glEnableVertexAttribArray = trace_uint, .glDisableVertexAttribArray = trace_uint,
        .eglMakeCurrent = trace_current, .eglSwapInterval = trace_interval,
        .eglDestroySurface = trace_destroy_surface, .eglCreateWindowSurface = trace_create_surface,
        .wl_egl_window_create = trace_create_window, .wl_egl_window_resize = trace_resize_window,
        .wl_egl_window_destroy = trace_destroy_window,
        .eglSwapBuffers = trace_full
    };
}

static Display host_display;
static EGLBoolean host_current(void *d, void *draw, void *read, void *context)
{
    (void)d;
    if (!context) ++trace.unbinds;
    else ++trace.binds;
    return draw == read;
}
static EGLBoolean host_destroy(void *d, void *surface)
{
    (void)d;
    ++trace.drops;
    return surface != NULL;
}
static void host_native_destroy(void *win) { if (win) ++trace.drops; }

// A real Window and draw recorder with an instrumented already-created
// swapchain. Any resize or second create on the warm path is a failure.
uint64_t omarchy_gl_trace_window(void)
{
    if (gl.egl || current || displays || debug_errors || trace.host) return 0;
    Window *w = calloc(1,sizeof(*w));
    if (!w) return 0;
    install_trace();
    gl.eglMakeCurrent = host_current;
    gl.eglDestroySurface = host_destroy;
    gl.wl_egl_window_destroy = host_native_destroy;
    memset(&trace,0,sizeof(trace));
    trace.host = 1;
    w->display = &host_display;
    w->surface = w->window = w;
    w->transparent = 1;
    w->shared = &host_display.classes[0];
    w->shared->context = w->shared;
    w->shared->quad_ebo = 7;
    w->shared->atlas_filter = GL_NEAREST;
    w->shared->reveal_prog = 20;
    w->shared->reveal_quad_vbo = 21;
    w->shared->reveal_blit_prog = 22;
    w->shared->reveal_mesh_ibo = 23;
    w->shared->reveal_u_size = 2;
    w->shared->reveal_blit_u_inv = 2;
    w->shared->reveal_u_center = 2;
    for (int i = 0; i < PROGRAM_COUNT; ++i)
        w->shared->programs[i] = (Program){i+1,0,textured(i) ? 1 : -1,generation,2,3,4};
    return HANDLE(w);
}

int32_t omarchy_gl_trace_thumb_end(void)
{
    Shared *s = &host_display.classes[0];
    int ok = trace.host && !current && trace.drops == 2 && !trace.invalid &&
             trace.thumb_gen >= 2 && trace.thumb_deleted == trace.thumb_gen &&
             !s->thumb_live_count && trace.thumb_mask == 3 && trace.thumb_draws >= 2;
    free(s->draws);
    free(s->vbuf);
    free(s->ibuf);
    host_display = (Display){0};
    gl = (Graphics){0};
    trace.host = 0;
    return ok;
}

int32_t omarchy_gl_trace_deck_end(int32_t wall)
{
    Shared *s = &host_display.classes[0];
    int ok = trace.host && !current && !trace.invalid && !trace.polls && trace.drops == 2 &&
        trace.binds == 1 && trace.unbinds == 1 && !s->pending;
    if (wall)
        ok = ok && trace.thumb_gen == 1 && trace.thumb_deleted == 1 &&
            !s->wall_tex && !s->wall_w && !s->wall_h && !s->wall_rev;
    else
        ok = ok && trace.full > 20 && trace.arrays == 1 && trace.deleted == RING_SIZE * 2 &&
            trace.translated && trace.deck && trace.transparent > 20 && trace.opaque == 1 &&
            !s->rgba_atlas && !s->wall_tex && !s->thumb_live_count && trace.thumb_gen <= 1;
    free(s->draws);
    free(s->vbuf);
    free(s->ibuf);
    host_display = (Display){0};
    gl = (Graphics){0};
    trace.host = 0;
    return ok;
}

int32_t omarchy_gl_trace_window_end(void)
{
    Shared *s = &host_display.classes[0];
    // Simulate the next mapped window on this context, never rebind the parked one.
    int pending = host_display.classes[0].pending != NULL;
    drain_buffers(&host_display.classes[0], 1);
    int ok = pending && trace.binds == 2 && trace.host && !current && trace.drops == 2 && trace.unbinds == 2 &&
             trace.full == 2 && trace.arrays == 1 && trace.deleted == RING_SIZE * 2 && !trace.invalid;
    free(s->draws);
    free(s->vbuf);
    free(s->ibuf);
    host_display = (Display){0};
    gl = (Graphics){0};
    trace.host = 0;
    return ok;
}

int32_t omarchy_gl_verify_stream(void)
{
    if (gl.egl || current || displays || debug_errors) return 0;
    install_trace();
    Display display = { .egl = &display, .damage = trace_damage };
    Shared *s = &display.classes[0];
    *s = (Shared){ .config = &display.classes[1], .context = s, .ring_vbo = {1,2,3}, .ring_ibo = {4,5,6}, .quad_ebo = 7,
        .atlas = 8, .atlas_filter = GL_NEAREST, .atlas_gen = 2, .atlas_rev = 5, .atlas_h = 256, .rgba_atlas = 9, .rgba_h = 128 };
    for (int i = 0; i < PROGRAM_COUNT; ++i)
        s->programs[i] = (Program){ i + 1, 0, textured(i) ? 1 : -1, generation, 2, 3, 4 };
    Window windows[2] = {0};
    OpaqueVert verts[3] = {0};
    uint16_t indices[3] = {0, 1, 2};
    Shared cold = {0};
    memset(&trace, 0, sizeof(trace));
    int ok = create_buffers(&cold) && trace.elements == 1 && !trace.polls && !trace.invalid;
    for (int i = 0; i < 6 && ok; ++i) {
        memset(&trace, 0, sizeof(trace));
        current = &windows[i % 2];
        current->display = &display;
        current->shared = s;
        uint64_t win = HANDLE(current);
        const int rect[] = {3, 7, 20, 30};
        if (!omarchy_gl_begin_frame(win, 128, 128, 0, 0, 0, 1)) { ok = 0; break; }
        // Two windows alternate over one shared atlas. Append, reuse, then change theme.
        static const uint8_t pixels[112 * 112 * 4] = {0};
        uint64_t gen = i >= 3 ? (uint64_t)i - 1 : 1, rev = i == 1 || i == 2 ? 2 : 1;
        uint64_t prior = omarchy_gl_rgba_revision(win, gen);
        if (prior != rev && !omarchy_gl_upload_rgba_region(win, pixels, sizeof(pixels),
            1024, 1024, rev == 2 ? 113 : 0, 0, 112, 112, prior == UINT64_MAX, gen, rev)) {
            ok = 0;
            break;
        }
        if (trace.allocs != (i == 0 || i >= 3) || trace.regions != (i != 2) ||
            omarchy_gl_rgba_revision(win, gen) != rev) trace.invalid = 1;
        omarchy_gl_draw_opaque(win, verts, 3, indices, 3, 128, 128);
        omarchy_gl_set_scissor(win, 3, 7, 20, 30);
        omarchy_gl_draw_rounded(win, &(RoundedQuad){0}, 1, 128, 128);
        omarchy_gl_draw_glyphs(win, &(GlyphQuad){0}, 1, 128, 128);
        omarchy_gl_clear_scissor(win);
        omarchy_gl_draw_rgba(win, &(RgbaQuad){0}, 1, 128, 128);
        omarchy_gl_draw_opaque(win, verts, 3, indices, 3, 128, 128);
        ok = !trace.arrays && !trace.elements && !trace.draws &&
             omarchy_gl_atlas_revision(win, 2, 256) == 5 &&
             omarchy_gl_end_frame_damage(win, rect, i % 2) &&
             trace.full == 1 - i % 2 && trace.damage == i % 2 &&
             !trace.invalid && !trace.polls && trace.arrays == 1 && trace.elements == 1 &&
             trace.vbo == 1u + (i + 1) % 3 && trace.draws == 5 && trace.scissors == 1 &&
             trace.clip_mask == 6 && trace.index[4] == 6 &&
             trace.vertex[0] == 0 && trace.vertex[1] == 72 && trace.vertex[2] == 360 &&
             trace.vertex[3] == 488 && trace.vertex[4] == 712;
    }
    // An out-of-range index must latch failure before any buffer or swap call.
    if (ok) {
        uint64_t win = HANDLE(current);
        indices[2] = 3;
        omarchy_gl_begin_frame(win, 128, 128, 0, 0, 0, 1);
        omarchy_gl_draw_opaque(win, verts, 3, indices, 3, 128, 128);
        ok = !omarchy_gl_end_frame(win) && trace.arrays == 1 && !trace.full;
    }
    // A 56 px downscale and a 111 px near-miss form one linear run; two exact
    // 112 px icons form a crisp run whose UVs reach the outer texel edges, and
    // replay leaves the icon atlas on GL_NEAREST. The glass rim never discards.
    if (ok) {
        uint64_t win = HANDLE(current);
        const float u0 = 0.5f / 1024.0f, u1 = 111.5f / 1024.0f;
        RgbaQuad icons[4] = {
            { .x = 2, .y = 2, .w = 56, .h = 56, .u0 = u0, .v0 = u0, .u1 = u1, .v1 = u1, .a = 1 },
            { .x = 6, .y = 6, .w = 112, .h = 111, .u0 = u0, .v0 = u0, .u1 = u1, .v1 = u1, .a = 1 },
            { .x = 4, .y = 4, .w = 112, .h = 112, .u0 = u0, .v0 = u0, .u1 = u1, .v1 = u1, .a = 1 },
            { .x = 8, .y = 8, .w = 112, .h = 112, .u0 = u0, .v0 = u0, .u1 = u1, .v1 = u1, .a = 1 } };
        memset(&trace, 0, sizeof(trace));
        ok = omarchy_gl_begin_frame(win, 128, 128, 0, 0, 0, 1) && s->rgba_w == 1024 && s->rgba_h == 1024;
        size_t first = s->count;
        omarchy_gl_draw_rgba(win, icons, 4, 128, 128);
        enum { VERT = sizeof(RgbaVert) / sizeof(float) };
        const Draw *d = &s->draws[first];
        const float *soft = (const float *)(s->vbuf + d[0].vertex_offset);
        const float *sharp = (const float *)(s->vbuf + d[1].vertex_offset);
        ok = ok && s->count == first + 2 && !d[0].crisp && d[1].crisp && d[0].count == 12 && d[1].count == 12 &&
             soft[6] == u0 && soft[VERT + 6] == u1 && sharp[6] == 0.0f && sharp[7] == 0.0f &&
             sharp[VERT + 6] == 112.0f / 1024.0f && sharp[2 * VERT + 7] == 112.0f / 1024.0f &&
             !s->recording_crisp && crisp_du == 0.0f &&
             omarchy_gl_end_frame(win) && s->rgba_filter == GL_NEAREST &&
             !strstr(HEX_GLASS_FS, "discard");
    }
    if (ok) {
        extern int32_t omarchy_os_memfd_create(const uint8_t *, size_t);
        int fd = omarchy_os_memfd_create((const uint8_t *)"lock",4);
        uint64_t win = HANDLE(current);
        const uint8_t xrgb[] = {1,2,3,0, 4,5,6,42}, rgba[] = {3,2,1,255, 6,5,4,255};
        memset(&trace,0,sizeof(trace));
        trace.wall = trace.blend = 1;
        ok = fd >= 0 && write(fd,xrgb,8) == 8 &&
            omarchy_gl_begin_frame(win,128,128,0,0,0,1) &&
            !omarchy_gl_upload_wallpaper_xrgb_fd(win,fd,2,2,1) &&
            omarchy_gl_upload_wallpaper_xrgb_fd(win,fd,2,1,1) &&
            omarchy_gl_upload_wallpaper_xrgb_fd(win,-1,2,1,1) && trace.uploads == 1 &&
            omarchy_gl_upload_wallpaper_xrgb_fd(win,fd,1,2,1) && trace.uploads == 2 &&
            omarchy_gl_upload_wallpaper_rgba(win,rgba,8,1,2,2) &&
            omarchy_gl_wallpaper_revision(win) == 2 && trace.uploads == 3;
        if (fd >= 0) close(fd);
        omarchy_gl_draw_wallpaper(win,(WallQuad[2]){{0}},2,128,128);
        omarchy_gl_draw_rounded(win,&(RoundedQuad){0},1,128,128);
        omarchy_gl_draw_glyphs(win,&(GlyphQuad){0},1,128,128);
        ok = ok && omarchy_gl_end_frame(win) && !trace.invalid && trace.draws == 3 &&
            trace.arrays == 1 && !trace.polls && trace.filters == 3 && trace.clamps == 3 && trace.wall_live == 1;
        omarchy_gl_destroy_wallpaper(win);
        omarchy_gl_destroy_wallpaper(win);
        ok = ok && !trace.wall_live && omarchy_gl_wallpaper_revision(win) == UINT64_MAX;
    }
    if (ok) ok = verify_panel_replay(current);
    if (ok) {
        windows[1].cached = calloc(1, sizeof(Draw));
        windows[1].capacity = sizeof(Draw);
        windows[1].count = 1;
        ok = windows[1].cached &&
             trace_resize_inplace(&windows[1], 1536, 2048) && trace_resize_inplace(&windows[0], 1536, 64) &&
             trace_resize_inplace(&windows[1], 2048, 1536) && trace_resize_inplace(&windows[0], 2048, 64) &&
             trace_resize_fallback(&windows[1], 0, 0, 1536, 2048) &&
             trace_resize_fallback(&windows[0], 1, 0, 2048, 64) &&
             trace_resize_fallback(&windows[0], 0, 1, 1536, 64) &&
             !omarchy_gl_resize_window(HANDLE(&windows[0]), 0, 64) &&
             !omarchy_gl_resize_window(HANDLE(&windows[0]), 64, 0);
        if (ok) {
            windows[0].wl_surface = windows[0].window = windows[0].surface = NULL;
            ok = !omarchy_gl_resize_window(HANDLE(&windows[0]), 64, 64);
        }
    }
    free(s->vbuf);
    free(s->ibuf);
    free(s->draws);
    current = NULL;
    gl = (Graphics){0};
    return ok;
}

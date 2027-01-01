// Record the real wallpaper requests in --self-test without opening a display.
// The synthetic surface has handle 3. Client proxies still use track/release.
#include <stdarg.h>
static struct {
    uint32_t version, id;
    int pools, regions, buffers, commits, damage[4], invalid;
    int margins, bottom, sizes, zone;
    uint32_t layer_height;
    int panel, roles, nulls, flushes, acks, scale, width, height, kb_off, attaches;
    void *vp, *scrim, *layers[2];
    void *callback, *front, *retired;
} wall_trace;

static uint32_t trace_version(void *p) { (void)p; return wall_trace.version; }
static void trace_destroy(void *p) { if (p == wall_trace.callback) wall_trace.callback = NULL; }
static int trace_flush(void *d) { (void)d; ++wall_trace.flushes; return 0; }
static int trace_listen(void *p, ListenerFn *listener, void *data)
{
    (void)p; (void)listener; (void)data;
    return 0;
}
static void *trace_data(void *p) { return *find_proxy(p); }

static void *trace_request(void *parent, uint32_t opcode, const Interface *type,
                           uint32_t version, uint32_t flags, ...)
{
    if (flags) return NULL;
    if (type) {
        void *handle = PTR(++wall_trace.id);
        if (wall_trace.panel) {
            va_list args;
            va_start(args,flags);
            if (type == &viewport_interface) {
                if (opcode != 1 || version != 1) wall_trace.invalid = 1;
                wall_trace.vp = handle;
                (void)va_arg(args,void *);
                wall_trace.scrim = va_arg(args,void *);
            } else if (type == &zwlr_layer_surface_v1_interface) {
                (void)va_arg(args,void *);
                void *surface = va_arg(args,void *);
                if (wall_trace.roles >= 2 || (surface == wall_trace.scrim) != (wall_trace.roles == 0))
                    wall_trace.invalid = 1;
                else wall_trace.layers[wall_trace.roles++] = handle;
            } else if (type == wl.buffer_interface) {
                (void)va_arg(args,void *);
                if (va_arg(args,int) || va_arg(args,int) != 1 || va_arg(args,int) != 1 ||
                    va_arg(args,int) != 4 || va_arg(args,unsigned) != 0u) wall_trace.invalid = 1;
            }
            va_end(args);
        }
        if (type == wl.shm_pool_interface) wall_trace.pools++;
        if (type == wl.buffer_interface) wall_trace.buffers++;
        if (type == wl.region_interface) wall_trace.regions++;
        if (type == wl.callback_interface) {
            if (wall_trace.callback) wall_trace.invalid = 1;
            wall_trace.callback = handle;
        }
        return handle;
    }
    if (wall_trace.panel) {
        va_list args;
        va_start(args,flags);
        if (parent == wall_trace.vp && opcode == 2) {
            wall_trace.width = va_arg(args,int);
            wall_trace.height = va_arg(args,int);
        } else if (parent == wall_trace.layers[0] || parent == wall_trace.layers[1]) {
            if (opcode == 4 && !va_arg(args,unsigned)) ++wall_trace.kb_off;
            if (opcode == 6) ++wall_trace.acks;
        } else if (opcode == 8 && parent == wall_trace.scrim) {
            wall_trace.scale = va_arg(args,int);
        } else if (opcode == 1) {
            if (!va_arg(args,void *)) ++wall_trace.nulls;
            else ++wall_trace.attaches;
        } else if (opcode == 6) ++wall_trace.commits;
        va_end(args);
        return NULL;
    }
    // Synthetic layer 4 belongs to surface 3.
    if (parent == PTR(4)) {
        if (opcode == 0 || opcode == 2) {
            va_list args;
            va_start(args, flags);
            if (opcode == 0) {
                wall_trace.sizes++;
                (void)va_arg(args, unsigned);
                wall_trace.layer_height = va_arg(args, unsigned);
            } else wall_trace.zone = va_arg(args, int);
            va_end(args);
        }
        if (opcode == 3) {
            va_list args;
            va_start(args, flags);
            int top = va_arg(args, int);
            int right = va_arg(args, int);
            wall_trace.bottom = va_arg(args, int);
            int left = va_arg(args, int);
            va_end(args);
            if (top || right || left) wall_trace.invalid = 1;
            wall_trace.margins++;
        }
        return NULL;
    }
    if (parent != PTR(3)) return NULL;
    va_list args;
    va_start(args,flags);
    if (opcode == 1) {
        void *buf = va_arg(args, void *);
        if (buf == wall_trace.front || wall_trace.retired) wall_trace.invalid = 1;
        wall_trace.retired = wall_trace.front;
        wall_trace.front = buf;
    } else if (opcode == 2 || opcode == 9) {
        if (opcode != (version >= 4 ? 9u : 2u)) wall_trace.invalid = 1;
        for (int i = 0; i < 4; i++) wall_trace.damage[i] = va_arg(args, int);
    } else if (opcode == 6) {
        wall_trace.commits++;
    }
    va_end(args);
    return NULL;
}

int32_t omarchy_wl_trace_begin(uint32_t version)
{
    static Interface types[5];
    if (wl.lib || wl.proxy_marshal_flags || proxies || pending) return 0;
    memset(&wall_trace, 0, sizeof(wall_trace));
    wall_trace.version = version;
    wall_trace.id = 10;
    wl.proxy_marshal_flags = trace_request;
    wl.proxy_get_version = trace_version;
    wl.proxy_add_listener = trace_listen;
    wl.proxy_get_user_data = trace_data;
    wl.proxy_destroy = trace_destroy;
    wl.callback_interface = types;
    wl.shm_pool_interface = types+1;
    wl.buffer_interface = types+2;
    wl.region_interface = types+3;
    wl.surface_interface = types+4;
    return 1;
}

// Deliver frame credit before releasing the previous buffer to exercise
// backpressure. No new pool, region or buffer may be made mid-transition.
int32_t omarchy_wl_trace_frame(int32_t frame, const int32_t *damage, size_t n)
{
    if (wl.proxy_marshal_flags != trace_request || wall_trace.invalid || n != 4 ||
        wall_trace.commits != frame || wall_trace.buffers != 2 || wall_trace.pools != 2 ||
        wall_trace.regions != 1 || !wall_trace.callback || !wall_trace.front) return 0;
    if (damage[2] && damage[3]) {
        for (int i = 0; i < 4; i++) {
            int value = damage[i];
            if (wall_trace.version == 3) {
                if (i < 2) value /= 2;
                else value = (damage[i-2]+value+1)/2 - damage[i-2]/2;
            }
            if (wall_trace.damage[i] != value) return 0;
        }
    }
    void *cb = wall_trace.callback;
    wall_trace.callback = NULL;
    on_callback_done(trace_data(cb),cb,frame*17);
    if (wall_trace.retired) {
        void *buf = wall_trace.retired;
        wall_trace.retired = NULL;
        on_buffer_release(trace_data(buf),buf);
    }
    memset(wall_trace.damage,0,sizeof(wall_trace.damage));
    return 1;
}

int32_t omarchy_wl_trace_zone(uint32_t height, int32_t zone)
{
    return !wall_trace.invalid && wall_trace.layer_height == height && wall_trace.zone == zone;
}

int32_t omarchy_wl_trace_layer(int32_t commits, int32_t sizes, int32_t bottom)
{
    return wl.proxy_marshal_flags == trace_request && !wall_trace.invalid &&
           wall_trace.commits == commits && wall_trace.margins == commits &&
           wall_trace.sizes == sizes && wall_trace.bottom == bottom;
}

int32_t omarchy_wl_trace_end(int32_t commits)
{
    if (wl.proxy_marshal_flags != trace_request) return 0;
    int ok = !wall_trace.invalid && !wall_trace.callback && !proxies && !pending &&
        wall_trace.commits == commits && wall_trace.buffers == (wall_trace.margins ? 0 : 4) &&
        wall_trace.pools == wall_trace.buffers;
    while (proxies) forget(&proxies);
    head = pending = 0;
    memset(&wl,0,sizeof(wl));
    return ok;
}

int32_t omarchy_wl_trace_panel_begin(void)
{
    static Interface surface_type;
    if (!omarchy_wl_trace_begin(4)) return 0;
    wl.surface_interface = &surface_type;
    wl.display_flush = trace_flush;
    wall_trace.panel = 1;
    return 1;
}

int32_t omarchy_wl_trace_panel_end(void)
{
    int ok = !proxies && !pending && !wall_trace.invalid && !wall_trace.callback &&
        wall_trace.roles == 2 && wall_trace.acks == 4 && wall_trace.kb_off >= 6 &&
        wall_trace.nulls == 4 && wall_trace.scale == 1 && wall_trace.width == 1024 &&
        wall_trace.height == 768 && wall_trace.pools == 3 && wall_trace.buffers == 3 &&
        wall_trace.attaches == 2 && wall_trace.flushes >= 2;
    while (proxies) forget(&proxies);
    head = pending = 0;
    memset(&wl,0,sizeof(wl));
    return ok;
}

int32_t omarchy_wl_trace_scrim_commits(void)
{
    if (wl.proxy_marshal_flags != trace_request || !wall_trace.panel || wall_trace.invalid ||
        wall_trace.attaches != wall_trace.commits) return -1;
    return wall_trace.commits;
}

int32_t omarchy_wl_verify_scrim(void)
{
    if (!omarchy_wl_trace_panel_begin()) return 0;
    uint64_t id = omarchy_wl_scrim_create(1,3,2,42);
    Scrim *s = PTR(id);
    int ok = s && global_type(11) == &viewporter_interface &&
        omarchy_wl_scrim_present(id,3,1024,768,0xff8040,.5f) &&
        *s->pixels[0] == 0x80804020u &&
        omarchy_wl_scrim_present(id,3,1024,768,0xff8040,.5f) &&
        omarchy_wl_scrim_present(id,3,1024,768,0xff8040,.5004f) && omarchy_wl_trace_scrim_commits() == 1 &&
        omarchy_wl_scrim_present(id,3,1024,768,0,.3f) && omarchy_wl_trace_scrim_commits() == 2 &&
        omarchy_wl_scrim_present(id,3,1024,768,0,.4f) &&
        !omarchy_wl_scrim_present(id,3,1024,768,0,.6f) && *s->pixels[0] == 0x80804020u;
    if (ok) {
        void *buf = PTR(s->buffers[0]);
        on_buffer_release(trace_data(buf),buf);
        WlEvent ev;
        ok = omarchy_wl_poll_event(&ev) && ev.tag == 42 &&
             omarchy_wl_scrim_present(id,3,768,1024,0xffffff,1) &&
             *s->pixels[0] == 0xffffffffu && wall_trace.scale == 1 &&
             wall_trace.width == 768 && wall_trace.height == 1024;
    }
    omarchy_wl_scrim_destroy(id);
    ok = ok && !proxies && !wall_trace.invalid && wall_trace.pools == 3 && wall_trace.buffers == 3;
    (void)omarchy_wl_trace_panel_end();
    return ok;
}

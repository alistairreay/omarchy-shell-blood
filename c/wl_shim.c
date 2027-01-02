// The shell owns one Wayland event loop. Only its dispatch thread touches this state.
#define _GNU_SOURCE 1
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <math.h>

#define PTR(h) ((void *)(uintptr_t)(h))
#define HANDLE(p) ((uint64_t)(uintptr_t)(p))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    int32_t kind, i0;
    uint32_t u0, u1, u2, u3;
    float f0, f1;
    uint64_t handle, tag;
} WlEvent;

_Static_assert(sizeof(WlEvent) == 48 && offsetof(WlEvent, handle) == 32, "WlEvent ABI");

enum {
    WL_EV_GLOBAL = 1, WL_EV_GLOBAL_REMOVE, WL_EV_CALLBACK_DONE,
    WL_EV_OUTPUT_SCALE, WL_EV_OUTPUT_MODE, WL_EV_OUTPUT_TRANSFORM,
    WL_EV_LAYER_CONFIGURE, WL_EV_LAYER_CLOSED, WL_EV_LOCK_LOCKED,
    WL_EV_LOCK_FINISHED, WL_EV_LOCK_SURFACE_CONFIGURE, WL_EV_SEAT_CAPS,
    WL_EV_PTR_ENTER, WL_EV_PTR_LEAVE, WL_EV_PTR_MOTION, WL_EV_PTR_BUTTON,
    WL_EV_TOUCH_DOWN, WL_EV_TOUCH_MOTION, WL_EV_TOUCH_UP, WL_EV_TOUCH_CANCEL,
    WL_EV_KB_ENTER, WL_EV_KB_LEAVE, WL_EV_KB_KEY, WL_EV_BUFFER_RELEASE = 24,
    WL_EV_OUTPUT_DONE,
    WL_EV_TOUCH_FRAME,
    WL_EV_PTR_AXIS,
    WL_EV_KB_MODIFIERS,
    WL_EV_KB_REPEAT_INFO,
    WL_EV_TOPLEVEL_NEW,
    WL_EV_TOPLEVEL_TITLE,
    WL_EV_TOPLEVEL_APP_ID,
    WL_EV_TOPLEVEL_STATE,
    WL_EV_TOPLEVEL_DONE,
    WL_EV_TOPLEVEL_CLOSED,
    WL_EV_TOPLEVEL_FINISHED,
    WL_EV_GAMMA_FAILED = 37,
    WL_EV_XDG_CONFIGURE = 38,
    WL_EV_XDG_CLOSE = 39
};
enum {
    WL_IFACE_COMPOSITOR = 1, WL_IFACE_LAYER_SHELL, WL_IFACE_SESSION_LOCK_MGR,
    WL_IFACE_IDLE_INHIBIT_MGR, WL_IFACE_SEAT, WL_IFACE_OUTPUT,
    WL_IFACE_SHM = 7, WL_IFACE_VIRTUAL_KBD_MGR = 8,
    WL_IFACE_FOREIGN_TOPLEVEL_MGR = 9, WL_IFACE_GAMMA_CONTROL_MGR = 10, WL_IFACE_VIEWPORTER = 11,
    WL_IFACE_XDG_WM_BASE = 12, WL_IFACE_XDG_DECORATION_MGR = 13
};
enum { WL_LAYER_BACKGROUND = 0, WL_CB_FRAME = 2, WL_CB_WALLPAPER_FRAME = 4, WL_MARSHAL_FLAG_DESTROY = 1 };

typedef struct wl_interface Interface;
typedef struct wl_message {
    const char *name, *signature;
    const Interface **types;
} Message;
struct wl_interface {
    const char *name;
    int version, method_count;
    const Message *methods;
    int event_count;
    const Message *events;
};

static const Interface zwlr_layer_surface_v1_interface;
static const Interface ext_session_lock_v1_interface;
static const Interface ext_session_lock_surface_v1_interface;
static const Interface zwp_idle_inhibitor_v1_interface;

// get_popup is never issued. Only its object type identity is needed here.
static const Interface xdg_popup_interface = { "xdg_popup", 1, 0, NULL, 0, NULL };
static const Interface xdg_positioner_interface = { "xdg_positioner", 2, 0, NULL, 0, NULL };
static const Interface xdg_surface_interface;
static const Interface xdg_toplevel_interface;
static const Interface zxdg_toplevel_decoration_v1_interface;
static const Interface *scalar_types[4];
static const Interface *xdg_pos_types[] = { &xdg_positioner_interface };
static const Interface *xdg_surf_types[] = { &xdg_surface_interface, NULL };
static const Interface *xdg_top_types[] = { &xdg_toplevel_interface };
static const Interface *xdg_popup_req_types[] = { &xdg_popup_interface, &xdg_surface_interface, &xdg_positioner_interface };
static const Interface *xdg_seat_types[4];
static const Interface *xdg_dec_types[] = { &zxdg_toplevel_decoration_v1_interface, &xdg_toplevel_interface };
static const Message viewport_methods[] = {
    {"destroy", "", NULL}, {"set_source", "ffff", scalar_types}, {"set_destination", "ii", scalar_types}
};
static const Interface viewport_interface = { "wp_viewport", 1, 3, viewport_methods, 0, NULL };
static const Interface *viewport_types[] = { &viewport_interface, NULL };
static const Message viewporter_methods[] = {
    {"destroy", "", NULL}, {"get_viewport", "no", viewport_types}
};
static const Interface viewporter_interface = { "wp_viewporter", 1, 2, viewporter_methods, 0, NULL };
static const Interface *layer_types[] = { &zwlr_layer_surface_v1_interface, NULL, NULL, NULL, NULL };
static const Interface *popup_types[] = { &xdg_popup_interface };
static const Interface *lock_types[] = { &ext_session_lock_v1_interface };
static const Interface *lock_surface_types[] = { &ext_session_lock_surface_v1_interface, NULL, NULL };
static const Interface *inhibitor_types[] = { &zwp_idle_inhibitor_v1_interface, NULL };

static const Message layer_shell_requests[] = {
    { "get_layer_surface", "no?ous", layer_types }, { "destroy", "3", scalar_types }
};
static const Interface zwlr_layer_shell_v1_interface = {
    "zwlr_layer_shell_v1", 4, 2, layer_shell_requests, 0, NULL
};
static const Message layer_surface_requests[] = {
    { "set_size", "uu", scalar_types },
    { "set_anchor", "u", scalar_types },
    { "set_exclusive_zone", "i", scalar_types },
    { "set_margin", "iiii", scalar_types },
    { "set_keyboard_interactivity", "u", scalar_types },
    { "get_popup", "o", popup_types },
    { "ack_configure", "u", scalar_types },
    { "destroy", "", scalar_types },
    { "set_layer", "2u", scalar_types }
};
static const Message layer_surface_events[] = {
    { "configure", "uuu", scalar_types }, { "closed", "", scalar_types }
};
static const Interface zwlr_layer_surface_v1_interface = {
    "zwlr_layer_surface_v1", 4, 9, layer_surface_requests, 2, layer_surface_events
};
static const Message lock_manager_requests[] = {
    { "destroy", "", scalar_types }, { "lock", "n", lock_types }
};
static const Interface ext_session_lock_manager_v1_interface = {
    "ext_session_lock_manager_v1", 1, 2, lock_manager_requests, 0, NULL
};
static const Message lock_requests[] = {
    { "destroy", "", scalar_types }, { "get_lock_surface", "noo", lock_surface_types },
    { "unlock_and_destroy", "", scalar_types }
};
static const Message lock_events[] = {
    { "locked", "", scalar_types }, { "finished", "", scalar_types }
};
static const Interface ext_session_lock_v1_interface = {
    "ext_session_lock_v1", 1, 3, lock_requests, 2, lock_events
};
static const Message lock_surface_requests[] = {
    { "destroy", "", scalar_types }, { "ack_configure", "u", scalar_types }
};
static const Message lock_surface_events[] = { { "configure", "uuu", scalar_types } };
static const Interface ext_session_lock_surface_v1_interface = {
    "ext_session_lock_surface_v1", 1, 2, lock_surface_requests, 1, lock_surface_events
};
static const Message inhibit_manager_requests[] = {
    { "destroy", "", scalar_types }, { "create_inhibitor", "no", inhibitor_types }
};
static const Interface zwp_idle_inhibit_manager_v1_interface = {
    "zwp_idle_inhibit_manager_v1", 1, 2, inhibit_manager_requests, 0, NULL
};
static const Message inhibitor_requests[] = { { "destroy", "", scalar_types } };
static const Interface zwp_idle_inhibitor_v1_interface = {
    "zwp_idle_inhibitor_v1", 1, 1, inhibitor_requests, 0, NULL
};

static const Message vkbd_requests[] = {
    { "keymap", "uhu", scalar_types }, { "key", "uuu", scalar_types },
    { "modifiers", "uuuu", scalar_types }, { "destroy", "", scalar_types }
};
static const Interface zwp_virtual_keyboard_v1_interface = {
    "zwp_virtual_keyboard_v1", 1, 4, vkbd_requests, 0, NULL
};
static const Interface *vkbd_types[] = { NULL, &zwp_virtual_keyboard_v1_interface };
static const Message vkbd_mgr_requests[] = { { "create_virtual_keyboard", "on", vkbd_types } };
static const Interface zwp_virtual_keyboard_manager_v1_interface = {
    "zwp_virtual_keyboard_manager_v1", 1, 1, vkbd_mgr_requests, 0, NULL
};

// Object arguments must reference the same core interfaces as libwayland.
static const Interface toplevel_interface, gamma_interface;
static const Interface *top_types[] = { &toplevel_interface };
static const Interface *seat_types[1], *output_types[1], *rect_types[5];
static const Interface *gamma_types[] = { &gamma_interface, NULL };
static const Message top_mgr_requests[] = { { "stop", "", scalar_types } };
static const Message top_mgr_events[] = {
    { "toplevel", "n", top_types }, { "finished", "", scalar_types }
};
static const Interface top_mgr_interface = {
    "zwlr_foreign_toplevel_manager_v1", 3, 1, top_mgr_requests, 2, top_mgr_events
};
static const Message top_requests[] = {
    { "set_maximized", "", scalar_types }, { "unset_maximized", "", scalar_types },
    { "set_minimized", "", scalar_types }, { "unset_minimized", "", scalar_types },
    { "activate", "o", seat_types }, { "close", "", scalar_types },
    { "set_rectangle", "oiiii", rect_types }, { "destroy", "", scalar_types },
    { "set_fullscreen", "2?o", output_types }, { "unset_fullscreen", "2", scalar_types }
};
static const Message top_events[] = {
    { "title", "s", scalar_types }, { "app_id", "s", scalar_types },
    { "output_enter", "o", output_types }, { "output_leave", "o", output_types },
    { "state", "a", scalar_types }, { "done", "", scalar_types },
    { "closed", "", scalar_types }, { "parent", "3?o", top_types }
};
static const Interface toplevel_interface = {
    "zwlr_foreign_toplevel_handle_v1", 3, 10, top_requests, 8, top_events
};
static const Message gamma_mgr_requests[] = {
    { "get_gamma_control", "no", gamma_types }, { "destroy", "", scalar_types }
};
static const Interface gamma_mgr_interface = {
    "zwlr_gamma_control_manager_v1", 1, 2, gamma_mgr_requests, 0, NULL
};
static const Message gamma_requests[] = {
    { "set_gamma", "h", scalar_types }, { "destroy", "", scalar_types }
};
static const Message gamma_events[] = {
    { "gamma_size", "u", scalar_types }, { "failed", "", scalar_types }
};
static const Interface gamma_interface = {
    "zwlr_gamma_control_v1", 1, 2, gamma_requests, 2, gamma_events
};

static const Message xdg_wm_base_requests[] = {
    { "destroy", "", scalar_types },
    { "create_positioner", "n", xdg_pos_types },
    { "get_xdg_surface", "no", xdg_surf_types },
    { "pong", "u", scalar_types }
};
static const Message xdg_wm_base_events[] = {
    { "ping", "u", scalar_types }
};
static const Interface xdg_wm_base_interface = {
    "xdg_wm_base", 2, 4, xdg_wm_base_requests, 1, xdg_wm_base_events
};
static const Message xdg_surface_requests[] = {
    { "destroy", "", scalar_types },
    { "get_toplevel", "n", xdg_top_types },
    { "get_popup", "n?oo", xdg_popup_req_types },
    { "set_window_geometry", "iiii", scalar_types },
    { "ack_configure", "u", scalar_types }
};
static const Message xdg_surface_events[] = {
    { "configure", "u", scalar_types }
};
static const Interface xdg_surface_interface = {
    "xdg_surface", 2, 5, xdg_surface_requests, 1, xdg_surface_events
};
static const Message xdg_toplevel_requests[] = {
    { "destroy", "", scalar_types },
    { "set_parent", "?o", xdg_top_types },
    { "set_title", "s", scalar_types },
    { "set_app_id", "s", scalar_types },
    { "show_window_menu", "ouii", xdg_seat_types },
    { "move", "ou", xdg_seat_types },
    { "resize", "ouu", xdg_seat_types },
    { "set_max_size", "ii", scalar_types },
    { "set_min_size", "ii", scalar_types },
    { "set_maximized", "", scalar_types },
    { "unset_maximized", "", scalar_types },
    { "set_fullscreen", "?o", output_types },
    { "unset_fullscreen", "", scalar_types },
    { "set_minimized", "", scalar_types }
};
static const Message xdg_toplevel_events[] = {
    { "configure", "iia", scalar_types },
    { "close", "", scalar_types }
};
static const Interface xdg_toplevel_interface = {
    "xdg_toplevel", 2, 14, xdg_toplevel_requests, 2, xdg_toplevel_events
};
static const Message xdg_dec_mgr_requests[] = {
    { "destroy", "", scalar_types },
    { "get_toplevel_decoration", "no", xdg_dec_types }
};
static const Interface zxdg_decoration_manager_v1_interface = {
    "zxdg_decoration_manager_v1", 1, 2, xdg_dec_mgr_requests, 0, NULL
};
static const Message xdg_dec_requests[] = {
    { "destroy", "", scalar_types },
    { "set_mode", "u", scalar_types },
    { "unset_mode", "", scalar_types }
};
static const Message xdg_dec_events[] = {
    { "configure", "u", scalar_types }
};
static const Interface zxdg_toplevel_decoration_v1_interface = {
    "zxdg_toplevel_decoration_v1", 1, 3, xdg_dec_requests, 1, xdg_dec_events
};

typedef void (*ListenerFn)(void);
static struct {
    void *lib;
    void *(*display_connect)(const char *);
    void *(*display_connect_to_fd)(int);
    void (*display_disconnect)(void *);
    int (*display_get_fd)(void *);
    int (*display_dispatch_pending)(void *);
    int (*display_prepare_read)(void *);
    int (*display_read_events)(void *);
    void (*display_cancel_read)(void *);
    int (*display_flush)(void *);
    void *(*proxy_marshal_flags)(void *, uint32_t, const Interface *, uint32_t, uint32_t, ...);
    int (*proxy_add_listener)(void *, ListenerFn *, void *);
    void (*proxy_destroy)(void *);
    uint32_t (*proxy_get_version)(void *);
    uint32_t (*proxy_get_id)(void *);
    void (*proxy_set_user_data)(void *, void *);
    void *(*proxy_get_user_data)(void *);
    const Interface *registry_interface, *compositor_interface, *surface_interface;
    const Interface *region_interface, *output_interface, *seat_interface;
    const Interface *pointer_interface, *touch_interface, *keyboard_interface, *callback_interface;
    const Interface *shm_interface, *shm_pool_interface, *buffer_interface;
} wl;

int32_t omarchy_wl_init(void)
{
    if (wl.lib) return 1;
    void *lib = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
#define LOAD(member) do { \
    void *sym = dlsym(lib, "wl_" #member); \
    if (!sym) goto fail; \
    _Static_assert(sizeof(wl.member) == sizeof(sym), "dlsym pointer size"); \
    memcpy(&wl.member, &sym, sizeof(sym)); \
} while (0)
    LOAD(display_connect);
    LOAD(display_connect_to_fd);
    LOAD(display_disconnect);
    LOAD(display_get_fd);
    LOAD(display_dispatch_pending);
    LOAD(display_prepare_read);
    LOAD(display_read_events);
    LOAD(display_cancel_read);
    LOAD(display_flush);
    LOAD(proxy_marshal_flags);
    LOAD(proxy_add_listener);
    LOAD(proxy_destroy);
    LOAD(proxy_get_version);
    LOAD(proxy_get_id);
    LOAD(proxy_set_user_data);
    LOAD(proxy_get_user_data);
    LOAD(registry_interface);
    LOAD(compositor_interface);
    LOAD(surface_interface);
    LOAD(region_interface);
    LOAD(output_interface);
    LOAD(seat_interface);
    LOAD(pointer_interface);
    LOAD(touch_interface);
    LOAD(keyboard_interface);
    LOAD(callback_interface);
    LOAD(shm_interface);
    LOAD(shm_pool_interface);
    LOAD(buffer_interface);
#undef LOAD
    seat_types[0] = vkbd_types[0] = xdg_seat_types[0] = wl.seat_interface;
    gamma_types[1] = output_types[0] = wl.output_interface;
    viewport_types[1] = rect_types[0] = xdg_surf_types[1] = wl.surface_interface;
    layer_types[1] = lock_surface_types[1] = inhibitor_types[1] = wl.surface_interface;
    layer_types[2] = lock_surface_types[2] = wl.output_interface;
    wl.lib = lib;
    return 1;
fail:
    dlclose(lib);
    memset(&wl, 0, sizeof(wl));
    return 0;
}

static WlEvent events[4096];
static size_t head, pending;
static int dispatch_error;

static void push(WlEvent ev)
{
    if (ev.kind == WL_EV_TOUCH_MOTION || ev.kind == WL_EV_PTR_MOTION) {
        size_t scan = pending < 64 ? pending : 64;
        for (size_t k = 1; k <= scan; ++k) {
            WlEvent *slot = &events[(head + pending - k) % COUNT(events)];
            if (slot->kind == ev.kind && slot->i0 == ev.i0) {
                *slot = ev;
                return;
            }
            if (slot->kind != WL_EV_TOUCH_MOTION && slot->kind != WL_EV_PTR_MOTION &&
                slot->kind != WL_EV_TOUCH_FRAME) {
                break;
            }
        }
    } else if (ev.kind == WL_EV_TOUCH_FRAME && pending > 0) {
        WlEvent *last = &events[(head + pending - 1) % COUNT(events)];
        if (last->kind == WL_EV_TOUCH_FRAME) return;
    }
    if (pending == COUNT(events)) {
        if (ev.kind == WL_EV_PTR_MOTION || ev.kind == WL_EV_TOUCH_MOTION || ev.kind == WL_EV_TOUCH_FRAME) {
            return;
        }
        dispatch_error = ENOBUFS;
        return;
    }
    events[(head + pending) % COUNT(events)] = ev;
    ++pending;
}

int32_t omarchy_wl_poll_event(WlEvent *ev)
{
    if (!ev) return 0;
    if (!pending) {
        *ev = (WlEvent){0};
        return 0;
    }
    *ev = events[head];
    head = (head + 1) % COUNT(events);
    --pending;
    return 1;
}

uint64_t omarchy_wl_connect(int32_t use_env_socket, const uint8_t *path, size_t len)
{
    if (!omarchy_wl_init()) return 0;
    if (use_env_socket) return HANDLE(wl.display_connect(NULL));
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (!path || !len || len >= sizeof(addr.sun_path) || memchr(path, 0, len)) return 0;
    memcpy(addr.sun_path, path, len);
    if (!memchr(path, '/', len)) return HANDLE(wl.display_connect(addr.sun_path));
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    socklen_t size = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len + 1);
    if (connect(fd, (struct sockaddr *)&addr, size) < 0) {
        int err = errno;
        close(fd);
        errno = err;
        return 0;
    }
    // libwayland takes ownership of fd even if connection setup fails.
    return HANDLE(wl.display_connect_to_fd(fd));
}

int32_t omarchy_wl_get_fd(uint64_t dpy)
{
    return dpy ? wl.display_get_fd(PTR(dpy)) : -1;
}

int32_t omarchy_wl_flush(uint64_t dpy)
{
    if (!dpy) return -1;
    if (wl.display_flush(PTR(dpy)) >= 0) return 0;
    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 1 : -1;
}

int32_t omarchy_wl_prepare_read(uint64_t dpy)
{
    return dpy ? wl.display_prepare_read(PTR(dpy)) : -1;
}

int32_t omarchy_wl_read_events(uint64_t dpy)
{
    if (!dpy) return -1;
    if (wl.display_read_events(PTR(dpy)) >= 0) return 0;
    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

void omarchy_wl_cancel_read(uint64_t dpy)
{
    if (dpy) wl.display_cancel_read(PTR(dpy));
}

int32_t omarchy_wl_dispatch_pending(uint64_t dpy)
{
    if (!dpy) return -1;
    int rc = wl.display_dispatch_pending(PTR(dpy));
    if (dispatch_error) {
        errno = dispatch_error;
        return -1;
    }
    return rc;
}

// Keep the full Blood tag in memory, including on ILP32. Track outstanding
// callbacks so a hidden/destroyed surface needn't receive another frame.
typedef struct ProxyData {
    struct ProxyData *next;
    void *proxy, *display, *frame_surface;
    uint64_t tag;
    int32_t kind;
    char *title, *app_id;
    void *gamma_output;
    uint32_t gamma_size, kelvin;
    void *xdg_surface;
    uint32_t xdg_w, xdg_h, xdg_states;
    int busy;
} ProxyData;
static ProxyData *proxies;

static ProxyData **find_proxy(void *p)
{
    ProxyData **link = &proxies;
    while (*link && (*link)->proxy != p) link = &(*link)->next;
    return link;
}

static void forget(ProxyData **link)
{
    ProxyData *data = *link;
    *link = data->next;
    free(data->title);
    free(data->app_id);
    free(data);
}

static void release(void *p, uint32_t opcode, uint32_t since)
{
    if (!p) return;
    ProxyData **link = find_proxy(p);
    if (*link) forget(link);
    if (since && wl.proxy_get_version(p) >= since)
        wl.proxy_marshal_flags(p, opcode, NULL, wl.proxy_get_version(p), WL_MARSHAL_FLAG_DESTROY);
    else
        wl.proxy_destroy(p);
}

static void reset_xkb(void);

void omarchy_wl_disconnect(uint64_t dpy)
{
    if (!dpy) return;
    reset_xkb();
    ProxyData **link = &proxies;
    while (*link) {
        if ((*link)->display == PTR(dpy)) {
            wl.proxy_destroy((*link)->proxy);
            forget(link);
        } else {
            link = &(*link)->next;
        }
    }
    wl.display_disconnect(PTR(dpy));
    head = pending = 0;
    dispatch_error = 0;
}

void omarchy_wl_proxy_destroy(uint64_t proxy)
{
    release(PTR(proxy), 0, 0);
}

uint32_t omarchy_wl_proxy_version(uint64_t proxy)
{
    return proxy ? wl.proxy_get_version(PTR(proxy)) : 0;
}

static uint64_t track(void *parent, void *p, void *listener, uint64_t tag,
                      uint32_t destroy_opcode, uint32_t destroy_since)
{
    if (!p) return 0;
    ProxyData *data = calloc(1, sizeof(*data));
    if (!data || (listener && wl.proxy_add_listener(p, listener, data) != 0)) {
        free(data);
        release(p, destroy_opcode, destroy_since);
        return 0;
    }
    ProxyData *owner = *find_proxy(parent);
    data->display = owner ? owner->display : parent;
    data->proxy = p;
    data->tag = tag;
    data->next = proxies;
    proxies = data;
    return HANDLE(p);
}

static const Interface *global_type(uint32_t id)
{
    switch (id) {
    case WL_IFACE_FOREIGN_TOPLEVEL_MGR: return &top_mgr_interface;
    case WL_IFACE_GAMMA_CONTROL_MGR: return &gamma_mgr_interface;
    case WL_IFACE_COMPOSITOR: return wl.compositor_interface;
    case WL_IFACE_LAYER_SHELL: return &zwlr_layer_shell_v1_interface;
    case WL_IFACE_SESSION_LOCK_MGR: return &ext_session_lock_manager_v1_interface;
    case WL_IFACE_IDLE_INHIBIT_MGR: return &zwp_idle_inhibit_manager_v1_interface;
    case WL_IFACE_SEAT: return wl.seat_interface;
    case WL_IFACE_OUTPUT: return wl.output_interface;
    case WL_IFACE_VIEWPORTER: return &viewporter_interface;
    case WL_IFACE_SHM: return wl.shm_interface;
    case WL_IFACE_VIRTUAL_KBD_MGR: return &zwp_virtual_keyboard_manager_v1_interface;
    case WL_IFACE_XDG_WM_BASE: return &xdg_wm_base_interface;
    case WL_IFACE_XDG_DECORATION_MGR: return &zxdg_decoration_manager_v1_interface;
    default: return NULL;
    }
}

static void on_global(void *data, void *registry, uint32_t name, const char *iface, uint32_t version)
{
    (void)data;
    for (uint32_t id = WL_IFACE_COMPOSITOR; id <= WL_IFACE_XDG_DECORATION_MGR; ++id) {
        const Interface *t = global_type(id);
        if (t && t->name && strcmp(t->name, iface) == 0) {
            push((WlEvent){ .kind = WL_EV_GLOBAL, .u0 = id, .u1 = name, .u2 = version,
                            .handle = HANDLE(registry) });
            break;
        }
    }
}

static void on_global_remove(void *data, void *registry, uint32_t name)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_GLOBAL_REMOVE, .u0 = name, .handle = HANDLE(registry) });
}

static struct {
    void (*global)(void *, void *, uint32_t, const char *, uint32_t);
    void (*global_remove)(void *, void *, uint32_t);
} registry_listener = { on_global, on_global_remove };

static void on_callback_done(void *data, void *cb, uint32_t serial)
{
    ProxyData *ctx = data;
    push((WlEvent){ .kind = WL_EV_CALLBACK_DONE, .i0 = ctx->kind, .tag = ctx->tag, .u0 = serial });
    forget(find_proxy(cb));
    wl.proxy_destroy(cb);
}

static struct {
    void (*done)(void *, void *, uint32_t);
} callback_listener = { on_callback_done };

static int32_t add_callback(void *parent, uint32_t opcode, int32_t kind, uint64_t tag, int frame)
{
    if (!parent) return 0;
    void *cb = wl.proxy_marshal_flags(parent, opcode, wl.callback_interface,
                                      wl.proxy_get_version(parent), 0, NULL);
    if (!track(parent, cb, &callback_listener, tag, 0, 0)) return 0;
    ProxyData *ctx = wl.proxy_get_user_data(cb);
    ctx->kind = kind;
    ctx->frame_surface = frame ? parent : NULL;
    return 1;
}

uint64_t omarchy_wl_get_registry(uint64_t dpy)
{
    if (!dpy) return 0;
    void *p = wl.proxy_marshal_flags(PTR(dpy), 1, wl.registry_interface,
                                     omarchy_wl_proxy_version(dpy), 0, NULL);
    return track(PTR(dpy), p, &registry_listener, 0, 0, 0);
}

int32_t omarchy_wl_display_sync(uint64_t dpy, int32_t cb_kind, uint64_t tag)
{
    return add_callback(PTR(dpy), 0, cb_kind, tag, 0);
}

// Globals identify their proxy in handle. Output and seat also carry the
// registry name in tag. Signed values use i0, coordinates use f0/f1.
static void ignore_done(void *data, void *p)
{
    (void)data; (void)p;
}

static void ignore_string(void *data, void *p, const char *s)
{
    (void)data; (void)p; (void)s;
}

static void on_output_done(void *data, void *p)
{
    push((WlEvent){ .kind = WL_EV_OUTPUT_DONE, .handle = HANDLE(p), .tag = ((ProxyData *)data)->tag });
}

static void on_geometry(void *data, void *p, int32_t x, int32_t y, int32_t w, int32_t h,
                        int32_t subpixel, const char *make, const char *model, int32_t transform)
{
    (void)x; (void)y; (void)w; (void)h; (void)subpixel; (void)make; (void)model;
    push((WlEvent){ .kind = WL_EV_OUTPUT_TRANSFORM, .handle = HANDLE(p),
                    .tag = ((ProxyData *)data)->tag, .i0 = transform });
}

static void on_mode(void *data, void *p, uint32_t flags, int32_t w, int32_t h, int32_t refresh)
{
    if (!(flags & 1u) || w <= 0 || h <= 0) return; // WL_OUTPUT_MODE_CURRENT
    push((WlEvent){ .kind = WL_EV_OUTPUT_MODE, .handle = HANDLE(p),
                    .tag = ((ProxyData *)data)->tag, .u0 = (uint32_t)w, .u1 = (uint32_t)h,
                    .u2 = flags, .i0 = refresh });
}

static void on_scale(void *data, void *p, int32_t scale)
{
    push((WlEvent){ .kind = WL_EV_OUTPUT_SCALE, .handle = HANDLE(p),
                    .tag = ((ProxyData *)data)->tag, .i0 = scale });
}

static struct {
    void (*geometry)(void *, void *, int32_t, int32_t, int32_t, int32_t, int32_t,
                     const char *, const char *, int32_t);
    void (*mode)(void *, void *, uint32_t, int32_t, int32_t, int32_t);
    void (*done)(void *, void *);
    void (*scale)(void *, void *, int32_t);
    void (*name)(void *, void *, const char *);
    void (*description)(void *, void *, const char *);
} output_listener = { on_geometry, on_mode, on_output_done, on_scale, ignore_string, ignore_string };

static void on_caps(void *data, void *seat, uint32_t caps)
{
    push((WlEvent){ .kind = WL_EV_SEAT_CAPS, .handle = HANDLE(seat),
                    .tag = ((ProxyData *)data)->tag, .u0 = caps });
}

static struct {
    void (*capabilities)(void *, void *, uint32_t);
    void (*name)(void *, void *, const char *);
} seat_listener = { on_caps, ignore_string };

static void ignore_format(void *data, void *p, uint32_t format)
{
    (void)data; (void)p; (void)format;
}
static struct { void (*format)(void *, void *, uint32_t); } shm_listener = { ignore_format };
static struct { void (*configure)(void *, void *, uint32_t); } xdg_decoration_listener = { ignore_format };

typedef struct { size_t size, alloc; uint32_t *data; } WlArray;

static void on_xdg_wm_base_ping(void *data, void *wm_base, uint32_t serial)
{
    (void)data;
    wl.proxy_marshal_flags(wm_base, 3, NULL, wl.proxy_get_version(wm_base), 0, serial);
}
static struct {
    void (*ping)(void *, void *, uint32_t);
} xdg_wm_base_listener = { on_xdg_wm_base_ping };

static void on_xdg_surface_configure(void *data, void *p, uint32_t serial)
{
    ProxyData *ctx = data;
    push((WlEvent){ .kind = WL_EV_XDG_CONFIGURE, .tag = ctx->tag, .handle = HANDLE(p),
                    .u0 = serial, .u1 = ctx->xdg_w, .u2 = ctx->xdg_h, .u3 = ctx->xdg_states });
}
static struct {
    void (*configure)(void *, void *, uint32_t);
} xdg_surface_listener = { on_xdg_surface_configure };

static void on_xdg_toplevel_configure(void *data, void *p, int32_t w, int32_t h, WlArray *states)
{
    (void)p;
    ProxyData *ctx = data;
    ProxyData *surf = ctx && ctx->xdg_surface ? *find_proxy(ctx->xdg_surface) : NULL;
    if (!surf) return;
    uint32_t mask = 0;
    if (states && states->data) {
        for (size_t i = 0; i < states->size / sizeof(uint32_t); ++i) {
            uint32_t st = states->data[i];
            if (st >= 1 && st <= 8) mask |= 1u << (st - 1);
        }
    }
    surf->xdg_w = w > 0 ? (uint32_t)w : 0;
    surf->xdg_h = h > 0 ? (uint32_t)h : 0;
    surf->xdg_states = mask;
}
static void on_xdg_toplevel_close(void *data, void *p)
{
    push((WlEvent){ .kind = WL_EV_XDG_CLOSE, .handle = HANDLE(p), .tag = ((ProxyData *)data)->tag });
}
static struct {
    void (*configure)(void *, void *, int32_t, int32_t, WlArray *);
    void (*close)(void *, void *);
} xdg_toplevel_listener = { on_xdg_toplevel_configure, on_xdg_toplevel_close };
static void top_string(char **dst, void *p, const char *s, int kind)
{
    char *copy = strdup(s ? s : "");
    if (!copy) { dispatch_error = ENOMEM; return; }
    free(*dst);
    *dst = copy;
    push((WlEvent){ .kind = kind, .handle = HANDLE(p) });
}
static void top_title(void *data, void *p, const char *s)
{
    top_string(&((ProxyData *)data)->title, p, s, WL_EV_TOPLEVEL_TITLE);
}
static void top_app_id(void *data, void *p, const char *s)
{
    top_string(&((ProxyData *)data)->app_id, p, s, WL_EV_TOPLEVEL_APP_ID);
}
static void top_state(void *data, void *p, WlArray *states)
{
    (void)data;
    uint32_t mask = 0;
    for (size_t i = 0; i < states->size / sizeof(uint32_t); ++i)
        if (states->data[i] < 4) mask |= 1u << states->data[i];
    push((WlEvent){ .kind = WL_EV_TOPLEVEL_STATE, .handle = HANDLE(p), .u0 = mask });
}
static void top_done(void *data, void *p)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_TOPLEVEL_DONE, .handle = HANDLE(p) });
}
static void top_closed(void *data, void *p)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_TOPLEVEL_CLOSED, .handle = HANDLE(p) });
}
static void ignore_object(void *data, void *p, void *obj) { (void)data; (void)p; (void)obj; }
static struct {
    void (*title)(void *, void *, const char *);
    void (*app_id)(void *, void *, const char *);
    void (*enter)(void *, void *, void *);
    void (*leave)(void *, void *, void *);
    void (*state)(void *, void *, WlArray *);
    void (*done)(void *, void *);
    void (*closed)(void *, void *);
    void (*parent)(void *, void *, void *);
} top_listener = { top_title, top_app_id, ignore_object, ignore_object, top_state,
                   top_done, top_closed, ignore_object };

static void top_new(void *data, void *mgr, void *p)
{
    (void)data;
    if (!track(mgr, p, &top_listener, HANDLE(mgr), 7, 1)) { dispatch_error = ENOMEM; return; }
    ((ProxyData *)wl.proxy_get_user_data(p))->kind = WL_EV_TOPLEVEL_NEW;
    push((WlEvent){ .kind = WL_EV_TOPLEVEL_NEW, .handle = HANDLE(p), .tag = HANDLE(mgr) });
}
static void top_finished(void *data, void *mgr)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_TOPLEVEL_FINISHED, .handle = HANDLE(mgr) });
    release(mgr, 0, 0);
}
static struct {
    void (*toplevel)(void *, void *, void *);
    void (*finished)(void *, void *);
} top_mgr_listener = { top_new, top_finished };

static ProxyData *top_handle(uint64_t handle)
{
    ProxyData *data = *find_proxy(PTR(handle));
    return data && data->kind == WL_EV_TOPLEVEL_NEW ? data : NULL;
}
static int32_t top_read(uint64_t h, uint8_t *out, size_t cap, int title)
{
    ProxyData *data = top_handle(h);
    if (!data) return 0;
    const char *s = title ? data->title : data->app_id;
    size_t n = s ? strlen(s) : 0;
    if (n > INT32_MAX) return 0;
    if (n && out && cap >= n) memcpy(out, s, n);
    return (int32_t)n;
}
int32_t omarchy_wl_toplevel_get_title(uint64_t h, uint8_t *out, size_t cap)
{
    return top_read(h, out, cap, 1);
}
int32_t omarchy_wl_toplevel_get_app_id(uint64_t h, uint8_t *out, size_t cap)
{
    return top_read(h, out, cap, 0);
}
void omarchy_wl_toplevel_activate(uint64_t h, uint64_t seat)
{
    if (top_handle(h) && seat)
        wl.proxy_marshal_flags(PTR(h), 4, NULL, omarchy_wl_proxy_version(h), 0, PTR(seat));
}
void omarchy_wl_toplevel_set_minimized(uint64_t h, int32_t minimized)
{
    if (top_handle(h))
        wl.proxy_marshal_flags(PTR(h), minimized ? 2 : 3, NULL, omarchy_wl_proxy_version(h), 0);
}
void omarchy_wl_toplevel_close(uint64_t h)
{
    if (top_handle(h)) wl.proxy_marshal_flags(PTR(h), 5, NULL, omarchy_wl_proxy_version(h), 0);
}
void omarchy_wl_toplevel_destroy(uint64_t h)
{
    if (top_handle(h)) release(PTR(h), 7, 1);
}

// Tanner Helland below daylight, normalized per channel at 6500 K.
void omarchy_wl_gamma_kelvin_rgb(uint32_t kelvin, float *rgb)
{
    if (!rgb) return;
    rgb[0] = rgb[1] = rgb[2] = 1.0f;
    if (!kelvin || kelvin >= 6500) return;
    double t = (kelvin < 1000 ? 1000 : kelvin) / 100.0;
    rgb[1] = (float)((99.4708025861 * log(t) - 161.1195681661) /
                     (99.4708025861 * log(65.0) - 161.1195681661));
    rgb[2] = t <= 19 ? 0 : (float)((138.5177312231 * log(t - 10) - 305.0447927307) /
                                    (138.5177312231 * log(55.0) - 305.0447927307));
}
void omarchy_wl_gamma_rgb_slice(uint32_t kelvin, float *rgb, size_t n)
{
    if (n >= 3) omarchy_wl_gamma_kelvin_rgb(kelvin, rgb);
}

static int send_lut(ProxyData *g)
{
    uint32_t n = g->gamma_size;
    if (n < 2 || n > (1u << 20)) return 0;
    size_t bytes = 3 * n * sizeof(uint16_t);
    int fd = memfd_create("orchard-gamma", MFD_CLOEXEC);
    if (fd < 0) return 0;
    int ok = 0;
    if (ftruncate(fd, bytes) == 0) {
        uint16_t *ramp = mmap(NULL, bytes, PROT_WRITE, MAP_SHARED, fd, 0);
        if (ramp != MAP_FAILED) {
            float rgb[3];
            omarchy_wl_gamma_kelvin_rgb(g->kelvin, rgb);
            for (unsigned c = 0; c < 3; ++c)
                for (uint32_t i = 0; i < n; ++i)
                    ramp[c * n + i] = (uint16_t)(65535.0 * rgb[c] * i / (n - 1) + 0.5);
            munmap(ramp, bytes);
            wl.proxy_marshal_flags(g->proxy, 0, NULL, 1, 0, fd);
            ok = 1;
        }
    }
    close(fd);
    return ok;
}
static void gamma_size(void *data, void *p, uint32_t n)
{
    ProxyData *g = data;
    g->gamma_size = n;
    if (!send_lut(g)) release(p, 1, 1);
}
static void gamma_failed(void *data, void *p)
{
    ProxyData *g = data;
    uint64_t output = HANDLE(g ? g->gamma_output : NULL);
    release(p, 1, 1);
    push((WlEvent){ .kind = WL_EV_GAMMA_FAILED, .handle = output });
}
static struct {
    void (*size)(void *, void *, uint32_t);
    void (*failed)(void *, void *);
} gamma_listener = { gamma_size, gamma_failed };

int32_t omarchy_wl_gamma_set_temp(uint64_t mgr, uint64_t output, uint32_t kelvin)
{
    if (!wl.lib || !output || (kelvin && kelvin < 1000)) return 0;
    int neutral = !kelvin || kelvin >= 6500;
    for (ProxyData *g = proxies; g; g = g->next) {
        if (g->gamma_output != PTR(output)) continue;
        if (neutral) { release(g->proxy, 1, 1); return 1; }
        g->kelvin = kelvin;
        return !g->gamma_size || send_lut(g);
    }
    if (neutral) return 1;
    if (!mgr) return 0;
    void *p = wl.proxy_marshal_flags(PTR(mgr), 0, &gamma_interface, 1, 0, NULL, PTR(output));
    if (!track(PTR(mgr), p, &gamma_listener, mgr, 1, 1)) return 0;
    ProxyData *g = wl.proxy_get_user_data(p);
    g->gamma_output = PTR(output);
    g->kelvin = kelvin;
    return 1; // gamma_size submits the latest temperature asynchronously.
}

uint64_t omarchy_wl_bind_global(uint64_t registry, uint32_t name, uint32_t id, uint32_t version)
{
    const Interface *iface = global_type(id);
    if (!registry || !iface || !version || iface->version <= 0) return 0;
    void *listener = NULL;
    uint32_t opcode = 0, since = 0;
    if (version > (uint32_t)iface->version) version = (uint32_t)iface->version;
    switch (id) {
    case WL_IFACE_COMPOSITOR:
        if (version > 4) version = 4;
        break;
    case WL_IFACE_OUTPUT:
        if (version > 4) version = 4;
        listener = &output_listener;
        since = 3;
        break;
    case WL_IFACE_SEAT:
        if (version > 7) version = 7;
        listener = &seat_listener;
        opcode = 3;
        since = 5;
        break;
    case WL_IFACE_SHM:
        version = 1;
        listener = &shm_listener;
        break;
    case WL_IFACE_FOREIGN_TOPLEVEL_MGR:
        listener = &top_mgr_listener;
        break;
    case WL_IFACE_GAMMA_CONTROL_MGR:
        opcode = 1;
        since = 1;
        break;
    case WL_IFACE_VIRTUAL_KBD_MGR:
        break; // Neither v1 global has a destroy request.
    case WL_IFACE_LAYER_SHELL:
        opcode = 1;
        since = 3;
        break;
    case WL_IFACE_XDG_WM_BASE:
        if (version > 2) version = 2;
        listener = &xdg_wm_base_listener;
        since = 1;
        break;
    case WL_IFACE_XDG_DECORATION_MGR:
        version = 1;
        since = 1;
        break;
    default:
        since = 1;
        break;
    }
    void *p = wl.proxy_marshal_flags(PTR(registry), 0, iface, version, 0,
                                     name, iface->name, version, NULL);
    return track(PTR(registry), p, listener, name, opcode, since);
}

void omarchy_wl_output_release(uint64_t output)
{
    omarchy_wl_gamma_set_temp(0, output, 0);
    release(PTR(output), 0, 3);
}
void omarchy_wl_seat_release(uint64_t seat) { release(PTR(seat), 3, 5); }

static float coord(int32_t fixed)
{
    return (float)fixed / 256.0f;
}

static void on_ptr_enter(void *data, void *p, uint32_t serial, void *surface, int32_t x, int32_t y)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_PTR_ENTER, .handle = HANDLE(surface), .u0 = serial,
                    .f0 = coord(x), .f1 = coord(y) });
}

static void on_ptr_leave(void *data, void *p, uint32_t serial, void *surface)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_PTR_LEAVE, .handle = HANDLE(surface), .u0 = serial });
}

static void on_ptr_motion(void *data, void *p, uint32_t time, int32_t x, int32_t y)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_PTR_MOTION, .u0 = time, .f0 = coord(x), .f1 = coord(y) });
}

static void on_ptr_button(void *data, void *p, uint32_t serial, uint32_t time,
                          uint32_t button, uint32_t state)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_PTR_BUTTON, .u0 = button, .u1 = state,
                    .u2 = serial, .u3 = time });
}

static void on_axis(void *data, void *p, uint32_t time, uint32_t axis, int32_t value)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_PTR_AXIS, .handle = HANDLE(p), .u0 = time, .u1 = axis, .f0 = coord(value) });
}

static void ignore_source(void *data, void *p, uint32_t source)
{
    (void)data; (void)p; (void)source;
}

static void ignore_stop(void *data, void *p, uint32_t time, uint32_t axis)
{
    (void)data; (void)p; (void)time; (void)axis;
}

static void on_discrete(void *data, void *p, uint32_t axis, int32_t steps)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_PTR_AXIS, .handle = HANDLE(p), .u1 = axis, .i0 = steps, .u2 = 1 });
}

static struct {
    void (*enter)(void *, void *, uint32_t, void *, int32_t, int32_t);
    void (*leave)(void *, void *, uint32_t, void *);
    void (*motion)(void *, void *, uint32_t, int32_t, int32_t);
    void (*button)(void *, void *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*axis)(void *, void *, uint32_t, uint32_t, int32_t);
    void (*frame)(void *, void *);
    void (*axis_source)(void *, void *, uint32_t);
    void (*axis_stop)(void *, void *, uint32_t, uint32_t);
    void (*axis_discrete)(void *, void *, uint32_t, int32_t);
} pointer_listener = {
    on_ptr_enter, on_ptr_leave, on_ptr_motion, on_ptr_button, on_axis, ignore_done,
    ignore_source, ignore_stop, on_discrete
};

static void on_touch_down(void *data, void *p, uint32_t serial, uint32_t time, void *surface,
                          int32_t id, int32_t x, int32_t y)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_TOUCH_DOWN, .handle = HANDLE(surface), .i0 = id,
                    .u0 = serial, .u1 = time, .f0 = coord(x), .f1 = coord(y) });
}

static void on_touch_up(void *data, void *p, uint32_t serial, uint32_t time, int32_t id)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_TOUCH_UP, .i0 = id, .u0 = serial, .u1 = time });
}

static void on_touch_motion(void *data, void *p, uint32_t time, int32_t id, int32_t x, int32_t y)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_TOUCH_MOTION, .i0 = id, .u0 = time,
                    .f0 = coord(x), .f1 = coord(y) });
}

static void on_touch_frame(void *data, void *p)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_TOUCH_FRAME, .handle = HANDLE(p) });
}

static void on_touch_cancel(void *data, void *p)
{
    (void)data; (void)p;
    push((WlEvent){ .kind = WL_EV_TOUCH_CANCEL });
}

static void ignore_shape(void *data, void *p, int32_t id, int32_t major, int32_t minor)
{
    (void)data; (void)p; (void)id; (void)major; (void)minor;
}

static void ignore_pair(void *data, void *p, int32_t a, int32_t b)
{
    (void)data; (void)p; (void)a; (void)b;
}

static struct {
    void (*down)(void *, void *, uint32_t, uint32_t, void *, int32_t, int32_t, int32_t);
    void (*up)(void *, void *, uint32_t, uint32_t, int32_t);
    void (*motion)(void *, void *, uint32_t, int32_t, int32_t, int32_t);
    void (*frame)(void *, void *);
    void (*cancel)(void *, void *);
    void (*shape)(void *, void *, int32_t, int32_t, int32_t);
    void (*orientation)(void *, void *, int32_t, int32_t);
} touch_listener = {
    on_touch_down, on_touch_up, on_touch_motion, on_touch_frame, on_touch_cancel, ignore_shape, ignore_pair
};

static struct {
    void *lib, *state, *map;
    uint32_t mods;
    void *(*context_new)(int);
    void (*context_unref)(void *);
    void *(*keymap_new_from_string)(void *, const char *, int, int);
    void (*keymap_unref)(void *);
    int (*keymap_key_repeats)(void *, uint32_t);
    void *(*state_new)(void *);
    void (*state_unref)(void *);
    uint32_t (*state_update_mask)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t (*state_key_get_utf32)(void *, uint32_t);
    int (*state_mod_name_is_active)(void *, const char *, int);
} xkb;

static int load_xkb(void)
{
    if (xkb.lib) return 1;
    void *lib = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
#define XKB(name) do { \
    void *addr = dlsym(lib, "xkb_" #name); \
    if (!addr) { dlclose(lib); return 0; } \
    memcpy(&xkb.name, &addr, sizeof(addr)); \
} while (0)
    XKB(context_new);
    XKB(context_unref);
    XKB(keymap_new_from_string);
    XKB(keymap_unref);
    XKB(keymap_key_repeats);
    XKB(state_new);
    XKB(state_unref);
    XKB(state_update_mask);
    XKB(state_key_get_utf32);
    XKB(state_mod_name_is_active);
#undef XKB
    xkb.lib = lib;
    return 1;
}

static void reset_xkb(void)
{
    if (xkb.state) xkb.state_unref(xkb.state);
    if (xkb.map) xkb.keymap_unref(xkb.map);
    xkb.state = xkb.map = NULL;
    xkb.mods = 0;
}

static void on_kb_keymap(void *data, void *kb, uint32_t fmt, int32_t fd, uint32_t size)
{
    (void)data; (void)kb;
    reset_xkb();
    if (fd < 0) return;
    struct stat st;
    if (fmt == 1 && size && size <= 16 * 1024 * 1024 && !fstat(fd, &st) &&
        st.st_size >= (off_t)size && load_xkb()) {
        const char *str = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (str != MAP_FAILED) {
            void *ctx = xkb.context_new(0);
            if (ctx) {
                if (!str[size - 1]) xkb.map = xkb.keymap_new_from_string(ctx, str, 1, 0);
                if (xkb.map) xkb.state = xkb.state_new(xkb.map);
                xkb.context_unref(ctx);
            }
            munmap((void *)str, size);
        }
    }
    close(fd);
}

uint32_t omarchy_wl_kb_key_utf32(uint32_t key)
{
    if (!xkb.state || key > UINT32_MAX - 8) return 0;
    uint32_t cp = xkb.state_key_get_utf32(xkb.state, key + 8);
    return cp < 32 || (cp >= 127 && cp < 160) || cp > 0x10ffff ||
           (cp >= 0xd800 && cp <= 0xdfff) ? 0 : cp;
}

uint32_t omarchy_wl_kb_mods(void) { return xkb.mods; }

static void on_kb_enter(void *data, void *kb, uint32_t serial, void *surface, void *keys)
{
    (void)data; (void)kb; (void)keys;
    push((WlEvent){ .kind = WL_EV_KB_ENTER, .handle = HANDLE(surface), .u0 = serial });
}

static void on_kb_leave(void *data, void *kb, uint32_t serial, void *surface)
{
    (void)data; (void)kb;
    push((WlEvent){ .kind = WL_EV_KB_LEAVE, .handle = HANDLE(surface), .u0 = serial });
}

static void on_kb_key(void *data, void *kb, uint32_t serial, uint32_t time,
                      uint32_t key, uint32_t state)
{
    (void)data; (void)kb;
    // Snapshot translation here: another modifiers event may be dispatched
    // before Blood drains the queue. Zero tag selects the fallback keymap.
    uint64_t tag = xkb.state ? 1u + omarchy_wl_kb_key_utf32(key) : 0;
    int no_repeat = xkb.state && (key > UINT32_MAX - 8 || !xkb.keymap_key_repeats(xkb.map, key + 8));
    push((WlEvent){ .kind = WL_EV_KB_KEY, .u0 = key, .u1 = state, .u2 = serial,
                    .u3 = time, .tag = tag, .i0 = no_repeat });
}

static void on_modifiers(void *data, void *kb, uint32_t serial, uint32_t depressed,
                         uint32_t latched, uint32_t locked, uint32_t group)
{
    (void)data; (void)serial;
    if (xkb.state) {
        xkb.state_update_mask(xkb.state, depressed, latched, locked, 0, 0, group);
        const char *names[] = { "Shift", "Lock", "Control", "Mod1", "Mod4" };
        xkb.mods = 0;
        for (unsigned i = 0; i < 5; ++i)
            if (xkb.state_mod_name_is_active(xkb.state, names[i], 1 << 3) > 0) xkb.mods |= 1u << i;
    } else {
        uint32_t mask = depressed | latched | locked;
        xkb.mods = (mask & 15) | ((mask & 64) >> 2);
    }
    push((WlEvent){ .kind = WL_EV_KB_MODIFIERS, .handle = HANDLE(kb), .u0 = xkb.mods,
                    .u1 = depressed, .u2 = locked });
}

static void on_repeat_info(void *data, void *kb, int32_t rate, int32_t delay)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_KB_REPEAT_INFO, .handle = HANDLE(kb), .i0 = rate,
                    .u0 = delay > 0 ? (uint32_t)delay : 0 });
}

static struct {
    void (*keymap)(void *, void *, uint32_t, int32_t, uint32_t);
    void (*enter)(void *, void *, uint32_t, void *, void *);
    void (*leave)(void *, void *, uint32_t, void *);
    void (*key)(void *, void *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*modifiers)(void *, void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*repeat_info)(void *, void *, int32_t, int32_t);
} keyboard_listener = {
    on_kb_keymap, on_kb_enter, on_kb_leave, on_kb_key, on_modifiers, on_repeat_info
};

static void *new_object(uint64_t parent, uint32_t opcode, const Interface *iface)
{
    if (!parent) return NULL;
    return wl.proxy_marshal_flags(PTR(parent), opcode, iface, omarchy_wl_proxy_version(parent), 0, NULL);
}

uint64_t omarchy_wl_seat_get_pointer(uint64_t seat)
{
    return track(PTR(seat), new_object(seat, 0, wl.pointer_interface), &pointer_listener, 0, 1, 3);
}

uint64_t omarchy_wl_seat_get_keyboard(uint64_t seat)
{
    return track(PTR(seat), new_object(seat, 1, wl.keyboard_interface), &keyboard_listener, 0, 0, 3);
}

uint64_t omarchy_wl_seat_get_touch(uint64_t seat)
{
    return track(PTR(seat), new_object(seat, 2, wl.touch_interface), &touch_listener, 0, 0, 3);
}

void omarchy_wl_pointer_release(uint64_t ptr) { release(PTR(ptr), 1, 3); }
void omarchy_wl_keyboard_release(uint64_t kb) { reset_xkb(); release(PTR(kb), 0, 3); }
void omarchy_wl_touch_release(uint64_t touch) { release(PTR(touch), 0, 3); }

uint64_t omarchy_wl_create_surface(uint64_t compositor)
{
    void *p = new_object(compositor, 0, wl.surface_interface);
    return track(PTR(compositor), p, NULL, 0, 0, 1);
}

static void cancel_frames(uint64_t surface)
{
    if (!surface) return;
    ProxyData **link = &proxies;
    while (*link) {
        if ((*link)->frame_surface == PTR(surface)) {
            wl.proxy_destroy((*link)->proxy);
            forget(link);
        } else {
            link = &(*link)->next;
        }
    }
}

void omarchy_wl_surface_attach_null(uint64_t surface)
{
    if (!surface) return;
    cancel_frames(surface);
    wl.proxy_marshal_flags(PTR(surface), 1, NULL, omarchy_wl_proxy_version(surface), 0, (void *)NULL, 0, 0);
}

void omarchy_wl_layer_unmap(uint64_t layer, uint64_t surface)
{
    if (layer) wl.proxy_marshal_flags(PTR(layer), 4, NULL, omarchy_wl_proxy_version(layer), 0, 0u);
    omarchy_wl_surface_attach_null(surface);
    if (surface) wl.proxy_marshal_flags(PTR(surface), 6, NULL, omarchy_wl_proxy_version(surface), 0);
}

void omarchy_wl_destroy_surface(uint64_t surface)
{
    cancel_frames(surface);
    release(PTR(surface), 0, 1);
}

void omarchy_wl_surface_set_buffer_scale(uint64_t surface, int32_t scale)
{
    uint32_t v = omarchy_wl_proxy_version(surface);
    if (v >= 3 && scale > 0) wl.proxy_marshal_flags(PTR(surface), 8, NULL, v, 0, scale);
}

void omarchy_wl_surface_set_opaque_rect(uint64_t compositor, uint64_t surface, int32_t w, int32_t h)
{
    if (!surface) return;
    void *region = NULL;
    if (w > 0 && h > 0) {
        region = new_object(compositor, 1, wl.region_interface);
        if (!region) return;
        wl.proxy_marshal_flags(region, 1, NULL, wl.proxy_get_version(region), 0, 0, 0, w, h);
    }
    wl.proxy_marshal_flags(PTR(surface), 4, NULL, omarchy_wl_proxy_version(surface), 0, region);
    if (region) release(region, 0, 1);
}

void omarchy_wl_surface_frame(uint64_t surface, uint64_t host_id)
{
    // This FFI call has no result. Report failure at dispatch instead of
    // leaving the shell waiting for a callback that cannot arrive.
    if (surface && !add_callback(PTR(surface), 3, WL_CB_FRAME, host_id, 1))
        dispatch_error = ENOMEM;
}

void omarchy_wl_surface_commit(uint64_t surface)
{
    if (surface) wl.proxy_marshal_flags(PTR(surface), 6, NULL, omarchy_wl_proxy_version(surface), 0);
}

void omarchy_wl_surface_set_empty_input_rect(uint64_t compositor, uint64_t surface)
{
    if (!surface) return;
    void *region = new_object(compositor, 1, wl.region_interface);
    if (!region) { dispatch_error = ENOMEM; return; }
    wl.proxy_marshal_flags(PTR(surface), 5, NULL, omarchy_wl_proxy_version(surface), 0, region);
    release(region, 0, 1);
}

void omarchy_wl_surface_set_input_rect(uint64_t compositor, uint64_t surface,
                                       int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!compositor || !surface || !wl.proxy_marshal_flags || !wl.region_interface) return;
    void *region = new_object(compositor, 1, wl.region_interface);
    if (!region) { dispatch_error = ENOMEM; return; }
    if (w > 0 && h > 0)
        wl.proxy_marshal_flags(region, 1, NULL, wl.proxy_get_version(region), 0, x, y, w, h);
    wl.proxy_marshal_flags(PTR(surface), 5, NULL, omarchy_wl_proxy_version(surface), 0, region);
    release(region, 0, 1);
}

static void on_buffer_release(void *data, void *buf)
{
    ((ProxyData *)data)->busy = 0;
    push((WlEvent){ .kind = WL_EV_BUFFER_RELEASE, .handle = HANDLE(buf),
                    .tag = ((ProxyData *)data)->tag });
}
static struct { void (*release)(void *, void *); } buffer_listener = { on_buffer_release };

int32_t omarchy_wl_wallpaper_frame(uint64_t surface, uint64_t tag)
{
    return surface && add_callback(PTR(surface), 3, WL_CB_WALLPAPER_FRAME, tag, 1);
}

static uint64_t shm_buffer(uint64_t shm, int32_t fd, int32_t w, int32_t h, uint64_t tag, uint32_t format)
{
    if (!shm || fd < 0 || w <= 0 || h <= 0 || w > INT32_MAX / 4 / h) return 0;
    // libwayland duplicates the fd. The caller retains ownership on every path.
    void *pool = wl.proxy_marshal_flags(PTR(shm), 0, wl.shm_pool_interface,
                                        omarchy_wl_proxy_version(shm), 0, NULL, fd, w * h * 4);
    if (!pool) return 0;
    void *buf = wl.proxy_marshal_flags(pool, 0, wl.buffer_interface, wl.proxy_get_version(pool),
                                       0, NULL, 0, w, h, w * 4, format);
    uint64_t handle = track(PTR(shm), buf, &buffer_listener, tag, 0, 1);
    release(pool, 1, 1);
    return handle;
}

uint64_t omarchy_wl_shm_create_buffer(uint64_t shm, int32_t fd, int32_t w, int32_t h, uint64_t tag)
{
    return shm_buffer(shm, fd, w, h, tag, 1u);
}

uint64_t omarchy_wl_shm_create_argb_buffer(uint64_t shm, int32_t fd, int32_t w, int32_t h, uint64_t tag)
{
    return shm_buffer(shm, fd, w, h, tag, 0u);
}

uint64_t omarchy_wl_get_viewport(uint64_t manager, uint64_t surface)
{
    if (!manager || !surface) return 0;
    void *vp = wl.proxy_marshal_flags(PTR(manager), 1, &viewport_interface, 1, 0, NULL, PTR(surface));
    return track(PTR(manager), vp, NULL, 0, 0, 1);
}

void omarchy_wl_viewport_destination(uint64_t vp, int32_t width, int32_t height)
{
    if (vp) wl.proxy_marshal_flags(PTR(vp), 2, NULL, 1, 0, width, height);
}

void omarchy_wl_viewporter_destroy(uint64_t manager) { release(PTR(manager), 0, 1); }
void omarchy_wl_viewport_destroy(uint64_t vp) { release(PTR(vp), 0, 1); }

typedef struct {
    uint64_t viewport, buffers[3];
    uint32_t *pixels[3];
    int width, height, mapped;
    uint32_t last;
} Scrim;

void omarchy_wl_scrim_destroy(uint64_t handle)
{
    Scrim *s = PTR(handle);
    if (!s) return;
    omarchy_wl_viewport_destroy(s->viewport);
    for (unsigned i = 0; i < COUNT(s->buffers); ++i) {
        release(PTR(s->buffers[i]), 0, 1);
        if (s->pixels[i]) munmap(s->pixels[i], 4);
    }
    free(s);
}

uint64_t omarchy_wl_scrim_create(uint64_t manager, uint64_t surface, uint64_t shm, uint64_t tag)
{
    Scrim *s = calloc(1, sizeof(*s));
    if (!s) return 0;
    s->viewport = omarchy_wl_get_viewport(manager, surface);
    if (!s->viewport) goto fail;
    for (unsigned i = 0; i < COUNT(s->buffers); ++i) {
        int fd = memfd_create("omarchy-scrim", MFD_CLOEXEC);
        if (fd < 0) goto fail;
        void *map = MAP_FAILED;
        if (!ftruncate(fd, 4)) map = mmap(NULL, 4, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
        if (map != MAP_FAILED) {
            s->pixels[i] = map;
            s->buffers[i] = omarchy_wl_shm_create_argb_buffer(shm, fd, 1, 1, tag);
        }
        close(fd);
        if (!s->buffers[i]) goto fail;
    }
    return HANDLE(s);
fail:
    omarchy_wl_scrim_destroy(HANDLE(s));
    return 0;
}

void omarchy_wl_scrim_reset(uint64_t handle)
{
    Scrim *s = PTR(handle);
    if (s) s->mapped = 0;
}

// Return zero under backpressure. Retry on release with the newest opacity.
int32_t omarchy_wl_scrim_present(uint64_t handle, uint64_t surface, int32_t width,
                                int32_t height, uint32_t rgb, float alpha)
{
    Scrim *s = PTR(handle);
    if (!s || !surface || width <= 0 || height <= 0) return 0;
    // Match draw_panel_scrim's byte rounding before premultiplication.
    uint32_t a = (uint32_t)(fminf(1.f, fmaxf(0.f, alpha)) * 255.f + .5f);
    uint32_t pixel = a << 24;
    for (unsigned j = 0; j < 24; j += 8)
        pixel |= ((((rgb >> j) & 255u) * a + 127) / 255) << j;
    int resize = !s->mapped || s->width != width || s->height != height;
    if (!resize && s->last == pixel) return 1;
    for (unsigned i = 0; i < COUNT(s->buffers); ++i) {
        void *buf = PTR(s->buffers[i]);
        ProxyData *data = *find_proxy(buf);
        if (!data || data->busy) continue;
        *s->pixels[i] = pixel;
        data->busy = 1;
        if (resize) {
            omarchy_wl_surface_set_buffer_scale(surface, 1);
            omarchy_wl_viewport_destination(s->viewport, width, height);
        }
        uint32_t v = omarchy_wl_proxy_version(surface);
        wl.proxy_marshal_flags(PTR(surface), 1, NULL, v, 0, buf, 0, 0);
        wl.proxy_marshal_flags(PTR(surface), 2, NULL, v, 0, 0, 0, width, height);
        omarchy_wl_surface_commit(surface);
        s->last = pixel;
        s->width = width;
        s->height = height;
        s->mapped = 1;
        return 1;
    }
    return 0;
}

void omarchy_wl_shm_commit_damage(uint64_t compositor, uint64_t surface, uint64_t buf,
                                  int32_t w, int32_t h, int32_t scale,
                                  int32_t dx, int32_t dy, int32_t dw, int32_t dh, int32_t opaque_set)
{
    if (!compositor || !surface || !buf || scale < 1 || w <= 0 || h <= 0 ||
        w % scale || h % scale || dx < 0 || dy < 0 || dw < 0 || dh < 0 ||
        dx > w-dw || dy > h-dh) return;
    uint32_t v = omarchy_wl_proxy_version(surface);
    if (!opaque_set) {
        omarchy_wl_surface_set_buffer_scale(surface, scale);
        omarchy_wl_surface_set_opaque_rect(compositor, surface, w / scale, h / scale);
    }
    wl.proxy_marshal_flags(PTR(surface), 1, NULL, v, 0, PTR(buf), 0, 0);
    if (dw && dh) {
        if (v >= 4) wl.proxy_marshal_flags(PTR(surface), 9, NULL, v, 0, dx, dy, dw, dh);
        else {
            int x = dx / scale, y = dy / scale;
            int right = (dx + dw - 1) / scale + 1, bottom = (dy + dh - 1) / scale + 1;
            wl.proxy_marshal_flags(PTR(surface), 2, NULL, v, 0, x, y, right-x, bottom-y);
        }
    }
    omarchy_wl_surface_commit(surface);
}

void omarchy_wl_buffer_destroy(uint64_t buf) { release(PTR(buf), 0, 1); }

uint64_t omarchy_wl_vkbd_create(uint64_t mgr, uint64_t seat)
{
    if (!mgr || !seat) return 0;
    void *p = wl.proxy_marshal_flags(PTR(mgr), 0, &zwp_virtual_keyboard_v1_interface,
                                     1, 0, PTR(seat), NULL);
    return track(PTR(mgr), p, NULL, 0, 3, 1);
}

void omarchy_wl_vkbd_keymap(uint64_t kb, uint32_t fmt, int32_t fd, uint32_t size)
{
    if (kb && fd >= 0) wl.proxy_marshal_flags(PTR(kb), 0, NULL, 1, 0, fmt, fd, size);
}

void omarchy_wl_vkbd_key(uint64_t kb, uint32_t time, uint32_t key, uint32_t state)
{
    if (kb) wl.proxy_marshal_flags(PTR(kb), 1, NULL, 1, 0, time, key, state);
}

void omarchy_wl_vkbd_modifiers(uint64_t kb, uint32_t depressed, uint32_t latched,
                               uint32_t locked, uint32_t group)
{
    if (kb) wl.proxy_marshal_flags(PTR(kb), 2, NULL, 1, 0, depressed, latched, locked, group);
}

void omarchy_wl_vkbd_destroy(uint64_t kb) { release(PTR(kb), 3, 1); }

static void configure(void *data, void *p, uint32_t serial, uint32_t w, uint32_t h, int32_t kind)
{
    push((WlEvent){ .kind = kind, .tag = ((ProxyData *)data)->tag, .handle = HANDLE(p),
                    .u0 = serial, .u1 = w, .u2 = h });
}

static void on_layer_configure(void *data, void *p, uint32_t serial, uint32_t w, uint32_t h)
{
    configure(data, p, serial, w, h, WL_EV_LAYER_CONFIGURE);
}

static void on_layer_closed(void *data, void *p)
{
    push((WlEvent){ .kind = WL_EV_LAYER_CLOSED, .handle = HANDLE(p), .tag = ((ProxyData *)data)->tag });
}

static struct {
    void (*configure)(void *, void *, uint32_t, uint32_t, uint32_t);
    void (*closed)(void *, void *);
} layer_listener = { on_layer_configure, on_layer_closed };

uint64_t omarchy_wl_get_layer_surface(uint64_t shell, uint64_t surface, uint64_t output,
                                      uint32_t layer, const uint8_t *ns, size_t len, uint64_t host_id)
{
    if (!shell || !surface || len == SIZE_MAX || (len && (!ns || memchr(ns, 0, len)))) return 0;
    char *name = malloc(len + 1);
    if (!name) return 0;
    if (len) memcpy(name, ns, len);
    name[len] = '\0';
    void *p = wl.proxy_marshal_flags(PTR(shell), 0, &zwlr_layer_surface_v1_interface,
                                     omarchy_wl_proxy_version(shell), 0, NULL,
                                     PTR(surface), PTR(output), layer, name);
    free(name);
    return track(PTR(shell), p, &layer_listener, host_id, 7, 1);
}

void omarchy_wl_layer_configure_props(uint64_t layer, uint32_t w, uint32_t h, uint32_t anchor,
                                      int32_t zone, int32_t top, int32_t right, int32_t bottom,
                                      int32_t left, uint32_t kb)
{
    if (!layer) return;
    void *p = PTR(layer);
    uint32_t v = wl.proxy_get_version(p);
    wl.proxy_marshal_flags(p, 0, NULL, v, 0, w, h);
    wl.proxy_marshal_flags(p, 1, NULL, v, 0, anchor);
    wl.proxy_marshal_flags(p, 2, NULL, v, 0, zone);
    wl.proxy_marshal_flags(p, 3, NULL, v, 0, top, right, bottom, left);
    if (kb == 2 && v < 4) kb = 1; // on_demand starts at v4; fall back to exclusive
    wl.proxy_marshal_flags(p, 4, NULL, v, 0, kb);
}

void omarchy_wl_layer_set_margin(uint64_t layer, int32_t top, int32_t right, int32_t bottom, int32_t left)
{
    if (layer) wl.proxy_marshal_flags(PTR(layer), 3, NULL, omarchy_wl_proxy_version(layer), 0,
                                      top, right, bottom, left);
}

void omarchy_wl_layer_set_layer(uint64_t layer, uint32_t value)
{
    uint32_t v = omarchy_wl_proxy_version(layer);
    if (v >= 2 && value <= 3) wl.proxy_marshal_flags(PTR(layer), 8, NULL, v, 0, value);
}

void omarchy_wl_layer_ack_configure(uint64_t layer, uint32_t serial)
{
    if (layer) wl.proxy_marshal_flags(PTR(layer), 6, NULL, omarchy_wl_proxy_version(layer), 0, serial);
}

void omarchy_wl_layer_destroy(uint64_t layer) { release(PTR(layer), 7, 1); }

static void on_locked(void *data, void *p)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_LOCK_LOCKED, .handle = HANDLE(p) });
}

static void on_finished(void *data, void *p)
{
    (void)data;
    push((WlEvent){ .kind = WL_EV_LOCK_FINISHED, .handle = HANDLE(p) });
}

static struct {
    void (*locked)(void *, void *);
    void (*finished)(void *, void *);
} lock_listener = { on_locked, on_finished };

static void on_lock_configure(void *data, void *p, uint32_t serial, uint32_t w, uint32_t h)
{
    configure(data, p, serial, w, h, WL_EV_LOCK_SURFACE_CONFIGURE);
}

static struct {
    void (*configure)(void *, void *, uint32_t, uint32_t, uint32_t);
} lock_surface_listener = { on_lock_configure };

uint64_t omarchy_wl_session_lock(uint64_t mgr)
{
    void *p = new_object(mgr, 1, &ext_session_lock_v1_interface);
    return track(PTR(mgr), p, &lock_listener, 0, 0, 1);
}

void omarchy_wl_session_lock_destroy(uint64_t lock) { release(PTR(lock), 0, 1); }
void omarchy_wl_session_lock_unlock_and_destroy(uint64_t lock) { release(PTR(lock), 2, 1); }

uint64_t omarchy_wl_session_lock_get_surface(uint64_t lock, uint64_t surface, uint64_t output,
                                             uint64_t host_id)
{
    if (!lock || !surface || !output) return 0;
    void *p = wl.proxy_marshal_flags(PTR(lock), 1, &ext_session_lock_surface_v1_interface,
                                     omarchy_wl_proxy_version(lock), 0, NULL, PTR(surface), PTR(output));
    return track(PTR(lock), p, &lock_surface_listener, host_id, 0, 1);
}

void omarchy_wl_lock_surface_ack_configure(uint64_t layer, uint32_t serial)
{
    if (layer) wl.proxy_marshal_flags(PTR(layer), 1, NULL, omarchy_wl_proxy_version(layer), 0, serial);
}

void omarchy_wl_lock_surface_destroy(uint64_t layer) { release(PTR(layer), 0, 1); }

uint64_t omarchy_wl_create_inhibitor(uint64_t mgr, uint64_t surface)
{
    if (!mgr || !surface) return 0;
    void *p = wl.proxy_marshal_flags(PTR(mgr), 1, &zwp_idle_inhibitor_v1_interface,
                                     omarchy_wl_proxy_version(mgr), 0, NULL, PTR(surface));
    return track(PTR(mgr), p, NULL, 0, 0, 1);
}

void omarchy_wl_inhibitor_destroy(uint64_t inhibitor) { release(PTR(inhibitor), 0, 1); }

void omarchy_wl_xdg_wm_base_destroy(uint64_t wm_base) { release(PTR(wm_base), 0, 1); }

uint64_t omarchy_wl_xdg_wm_base_get_surface(uint64_t wm_base, uint64_t surface, uint64_t host_id)
{
    if (!wm_base || !surface) return 0;
    void *p = wl.proxy_marshal_flags(PTR(wm_base), 2, &xdg_surface_interface,
                                     omarchy_wl_proxy_version(wm_base), 0, NULL, PTR(surface));
    return track(PTR(wm_base), p, &xdg_surface_listener, host_id, 0, 1);
}

uint64_t omarchy_wl_xdg_surface_get_toplevel(uint64_t xdg_surface, uint64_t host_id)
{
    if (!xdg_surface) return 0;
    void *p = wl.proxy_marshal_flags(PTR(xdg_surface), 1, &xdg_toplevel_interface,
                                     omarchy_wl_proxy_version(xdg_surface), 0, NULL);
    uint64_t handle = track(PTR(xdg_surface), p, &xdg_toplevel_listener, host_id, 0, 1);
    if (handle) {
        ProxyData *ctx = *find_proxy(p);
        if (ctx) ctx->xdg_surface = PTR(xdg_surface);
    }
    return handle;
}

void omarchy_wl_xdg_surface_ack_configure(uint64_t xdg_surface, uint32_t serial)
{
    if (xdg_surface)
        wl.proxy_marshal_flags(PTR(xdg_surface), 4, NULL, omarchy_wl_proxy_version(xdg_surface), 0, serial);
}

void omarchy_wl_xdg_surface_set_window_geometry(uint64_t xdg_surface, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (xdg_surface && w > 0 && h > 0)
        wl.proxy_marshal_flags(PTR(xdg_surface), 3, NULL, omarchy_wl_proxy_version(xdg_surface), 0, x, y, w, h);
}

void omarchy_wl_xdg_surface_destroy(uint64_t xdg_surface) { release(PTR(xdg_surface), 0, 1); }

static void xdg_toplevel_set_string(uint64_t toplevel, uint32_t opcode, const uint8_t *s, size_t len)
{
    if (!toplevel || len == SIZE_MAX || (len && (!s || memchr(s, 0, len)))) return;
    char stack[256];
    char *buf = len < sizeof(stack) ? stack : malloc(len + 1);
    if (!buf) return;
    if (len) memcpy(buf, s, len);
    buf[len] = '\0';
    wl.proxy_marshal_flags(PTR(toplevel), opcode, NULL, omarchy_wl_proxy_version(toplevel), 0, buf);
    if (buf != stack) free(buf);
}

void omarchy_wl_xdg_toplevel_set_title(uint64_t toplevel, const uint8_t *title, size_t len)
{
    xdg_toplevel_set_string(toplevel, 2, title, len);
}

void omarchy_wl_xdg_toplevel_set_app_id(uint64_t toplevel, const uint8_t *app_id, size_t len)
{
    xdg_toplevel_set_string(toplevel, 3, app_id, len);
}

void omarchy_wl_xdg_toplevel_set_min_size(uint64_t toplevel, int32_t w, int32_t h)
{
    if (toplevel && w >= 0 && h >= 0)
        wl.proxy_marshal_flags(PTR(toplevel), 8, NULL, omarchy_wl_proxy_version(toplevel), 0, w, h);
}

void omarchy_wl_xdg_toplevel_set_maximized(uint64_t toplevel)
{
    if (toplevel) wl.proxy_marshal_flags(PTR(toplevel), 9, NULL, omarchy_wl_proxy_version(toplevel), 0);
}

void omarchy_wl_xdg_toplevel_unset_maximized(uint64_t toplevel)
{
    if (toplevel) wl.proxy_marshal_flags(PTR(toplevel), 10, NULL, omarchy_wl_proxy_version(toplevel), 0);
}

void omarchy_wl_xdg_toplevel_destroy(uint64_t toplevel) { release(PTR(toplevel), 0, 1); }

void omarchy_wl_xdg_decoration_mgr_destroy(uint64_t mgr) { release(PTR(mgr), 0, 1); }

uint64_t omarchy_wl_xdg_decoration_get_toplevel(uint64_t mgr, uint64_t toplevel)
{
    if (!mgr || !toplevel) return 0;
    void *p = wl.proxy_marshal_flags(PTR(mgr), 1, &zxdg_toplevel_decoration_v1_interface,
                                     1, 0, NULL, PTR(toplevel));
    return track(PTR(mgr), p, &xdg_decoration_listener, 0, 0, 1);
}

void omarchy_wl_xdg_decoration_set_mode(uint64_t dec, uint32_t mode)
{
    if (dec) wl.proxy_marshal_flags(PTR(dec), 1, NULL, 1, 0, mode);
}

void omarchy_wl_xdg_decoration_destroy(uint64_t dec) { release(PTR(dec), 0, 1); }

#include "wl_verify.h"

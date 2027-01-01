#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64

#include "dbus_shim.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define NOTIF "org.freedesktop.Notifications"
#define NOTIF_PATH "/org/freedesktop/Notifications"
#define DBUS "org.freedesktop.DBus"
#define DBUS_PATH "/org/freedesktop/DBus"
#define MPRIS "org.mpris.MediaPlayer2."
#define PLAYER MPRIS "Player"
#define PLAYER_PATH "/org/mpris/MediaPlayer2"
#define CHANGED "type='signal',interface='" DBUS ".Properties',member='PropertiesChanged',"
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Keep all sd-bus objects opaque, including the callback error parameter. */
typedef struct sd_bus sd_bus;
typedef struct sd_bus_message sd_bus_message;
typedef struct sd_bus_error sd_bus_error;
typedef struct sd_bus_slot sd_bus_slot;
typedef int (*Handler)(sd_bus_message *, void *, sd_bus_error *);

#define BUS_API(X) \
    X(int, default_user, (sd_bus **)) \
    X(int, default_system, (sd_bus **)) \
    X(int, request_name, (sd_bus *, const char *, uint64_t)) \
    X(int, get_unique_name, (sd_bus *, const char **)) \
    X(int, add_object, (sd_bus *, sd_bus_slot **, const char *, Handler, void *)) \
    X(int, add_match, (sd_bus *, sd_bus_slot **, const char *, Handler, void *)) \
    X(sd_bus_slot *, slot_unref, (sd_bus_slot *)) \
    X(sd_bus *, flush_close_unref, (sd_bus *)) \
    X(int, process, (sd_bus *, sd_bus_message **)) \
    X(int, flush, (sd_bus *)) \
    X(int, get_fd, (sd_bus *)) \
    X(int, get_events, (sd_bus *)) \
    X(int, get_timeout, (sd_bus *, uint64_t *)) \
    X(int, send, (sd_bus *, sd_bus_message *, uint64_t *)) \
    X(int, call, (sd_bus *, sd_bus_message *, uint64_t, sd_bus_error *, sd_bus_message **)) \
    X(int, message_is_method_call, (sd_bus_message *, const char *, const char *)) \
    X(int, message_has_signature, (sd_bus_message *, const char *)) \
    X(const char *, message_get_sender, (sd_bus_message *)) \
    X(int, message_new_method_return, (sd_bus_message *, sd_bus_message **)) \
    X(int, message_new_method_call, (sd_bus *, sd_bus_message **, const char *, const char *, const char *, const char *)) \
    X(int, message_new_signal, (sd_bus *, sd_bus_message **, const char *, const char *, const char *)) \
    X(int, message_set_expect_reply, (sd_bus_message *, int)) \
    X(int, message_append_basic, (sd_bus_message *, char, const void *)) \
    X(int, message_open_container, (sd_bus_message *, char, const char *)) \
    X(int, message_close_container, (sd_bus_message *)) \
    X(int, message_read_basic, (sd_bus_message *, char, void *)) \
    X(int, message_peek_type, (sd_bus_message *, char *, const char **)) \
    X(int, message_enter_container, (sd_bus_message *, char, const char *)) \
    X(int, message_exit_container, (sd_bus_message *)) \
    X(int, message_skip, (sd_bus_message *, const char *)) \
    X(sd_bus_message *, message_unref, (sd_bus_message *))

#define DECLARE(ret, name, args) ret (*name) args;
static struct { BUS_API(DECLARE) } bus;
#undef DECLARE

static void *library;

static int load_bus(void)
{
    library = dlopen("libsystemd.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!library)
        return -ENOENT;
#define RESOLVE(ret, name, args) \
    bus.name = dlsym(library, "sd_bus_" #name); \
    if (!bus.name) return -ENOSYS;
    BUS_API(RESOLVE)
#undef RESOLVE
    return 0;
}

enum { QUEUE_SIZE = 128, USER_READY = 1, SYSTEM_READY = 2 };
enum { CMD_CLOSED, CMD_ACTION, CMD_REPLY, CMD_MEDIA };

typedef struct {
    int kind;
    uint32_t id, value;
    char *text;
} Command;

/* lifecycle serializes start/stop. lock protects both queues, the public
 * descriptors and readiness. Never hold lock over a bus call or a join. */
static pthread_mutex_t lifecycle = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t started = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static int joinable;
static int startup, stopping, ready, user_connected;
static int opening_fd = -1, cancellable_open;
static int out_evfd = -1, cmd_evfd = -1;
static OmarchyDbusEvent events[QUEUE_SIZE];
static Command commands[QUEUE_SIZE];
static size_t ev_head, ev_count, cmd_head, cmd_count;

static void wake_fd(int fd)
{
    uint64_t n = 1;
    while (write(fd, &n, sizeof(n)) < 0 && errno == EINTR) {}
}

static void drain_fd(int fd)
{
    uint64_t n;
    /* A single non-semaphore eventfd read clears the entire counter. */
    while (read(fd, &n, sizeof(n)) < 0 && errno == EINTR) {}
}

int32_t omarchy_dbus_fd(void)
{
    pthread_mutex_lock(&lock);
    int fd = out_evfd;
    pthread_mutex_unlock(&lock);
    return fd;
}

void omarchy_dbus_drain_fd(void)
{
    pthread_mutex_lock(&lock);
    if (out_evfd >= 0)
        drain_fd(out_evfd);
    pthread_mutex_unlock(&lock);
}

int32_t omarchy_dbus_is_ready(void)
{
    pthread_mutex_lock(&lock);
    int bits = ready;
    pthread_mutex_unlock(&lock);
    return bits;
}

static void push_event(const OmarchyDbusEvent *ev)
{
    pthread_mutex_lock(&lock);
    size_t tail = (ev_head + ev_count) % QUEUE_SIZE;
    OmarchyDbusEvent *last = &events[(tail + QUEUE_SIZE - 1) % QUEUE_SIZE];
    if (ev_count && last->kind == ev->kind && ev->kind == OMARCHY_DBUS_EV_HW_CHANGED) {
        if (ev->hw_mask & OMARCHY_HW_POWER_ONLINE)
            last->hw_mask &= ~OMARCHY_HW_POWER_OFFLINE;
        if (ev->hw_mask & OMARCHY_HW_POWER_OFFLINE)
            last->hw_mask &= ~OMARCHY_HW_POWER_ONLINE;
        last->hw_mask |= ev->hw_mask;
    } else if (ev_count && last->kind == ev->kind && ev->kind == OMARCHY_DBUS_EV_MEDIA_CHANGED) {
        *last = *ev;
    } else {
        events[tail] = *ev;
        if (ev_count == QUEUE_SIZE)
            ev_head = (ev_head + 1) % QUEUE_SIZE; /* discard oldest on overflow */
        else
            ++ev_count;
    }
    wake_fd(out_evfd);
    pthread_mutex_unlock(&lock);
}

int32_t omarchy_dbus_poll_event(OmarchyDbusEvent *out_ev)
{
    if (!out_ev)
        return -EINVAL;
    pthread_mutex_lock(&lock);
    int have = ev_count != 0;
    if (have) {
        *out_ev = events[ev_head];
        ev_head = (ev_head + 1) % QUEUE_SIZE;
        --ev_count;
    } else {
        out_ev->kind = OMARCHY_DBUS_EV_NONE;
    }
    pthread_mutex_unlock(&lock);
    return have;
}

static int enqueue(Command cmd, const uint8_t *ptr, size_t len)
{
    if (cmd.kind == CMD_ACTION || cmd.kind == CMD_REPLY) {
        if (len > UINT32_MAX - 1u)
            return -E2BIG;
        if (len && (!ptr || memchr(ptr, 0, len)))
            return -EINVAL;
        cmd.text = malloc(len + 1);
        if (!cmd.text)
            return -ENOMEM;
        if (len)
            memcpy(cmd.text, ptr, len);
        cmd.text[len] = 0;
    }

    int result = 0;
    pthread_mutex_lock(&lock);
    if (!user_connected || stopping || (cmd.kind != CMD_MEDIA && !(ready & USER_READY)))
        result = -ENOTCONN;
    else if (cmd_count == QUEUE_SIZE)
        result = -ENOBUFS;
    else {
        commands[(cmd_head + cmd_count) % QUEUE_SIZE] = cmd;
        ++cmd_count;
        wake_fd(cmd_evfd);
    }
    pthread_mutex_unlock(&lock);
    if (result < 0)
        free(cmd.text);
    return result;
}

int32_t omarchy_dbus_notif_closed(uint32_t id, uint32_t reason)
{
    return enqueue((Command){CMD_CLOSED, id, reason, NULL}, NULL, 0);
}

int32_t omarchy_dbus_notif_action(uint32_t id, const uint8_t *action_key, size_t action_key_len)
{
    return enqueue((Command){CMD_ACTION, id, 0, NULL}, action_key, action_key_len);
}

int32_t omarchy_dbus_notif_reply(uint32_t id, const uint8_t *text, size_t text_len)
{
    return enqueue((Command){CMD_REPLY, id, 0, NULL}, text, text_len);
}

static const char *const methods[] = {NULL, "PlayPause", "Next", "Previous", "Play", "Pause"};

int32_t omarchy_dbus_media_cmd(uint32_t cmd)
{
    if (!cmd || cmd >= COUNT(methods))
        return -EINVAL;
    return enqueue((Command){CMD_MEDIA, 0, cmd, NULL}, NULL, 0);
}

/* Only the worker accesses the two connections, slots and cached player. */
typedef struct {
    sd_bus *conn;
    sd_bus_slot *slots[8];
} Connection;

typedef struct {
    Connection user, system;
    uint32_t next_id;
    OmarchyDbusEvent media;
} Worker;

#define TRY(expr) do { int rc_ = (expr); if (rc_ < 0) return rc_; } while (0)
#define REQUIRE(expr) do { int rc_ = (expr); if (rc_ <= 0) return rc_ ? rc_ : -EBADMSG; } while (0)

static uint32_t copy_text(uint8_t *dst, size_t cap, const char *src)
{
    size_t n = strnlen(src, cap);
    if (n == cap) {
        --n;
        while (n && ((uint8_t)src[n] & 0xc0) == 0x80)
            --n;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
    return (uint32_t)n;
}

#define COPY(ev, field, src) \
    ((ev)->field##_len = copy_text((ev)->field, sizeof((ev)->field), (src)))

static int read_text(sd_bus_message *m, uint8_t *dst, size_t cap, uint32_t *len)
{
    const char *s;
    REQUIRE(bus.message_read_basic(m, 's', &s));
    *len = copy_text(dst, cap, s);
    return 0;
}

#define READ_TEXT(m, ev, field) read_text(m, (ev)->field, sizeof((ev)->field), &(ev)->field##_len)

typedef int (*Property)(sd_bus_message *, OmarchyDbusEvent *, const char *, const char *);

/* Enter a{sv} once per dictionary. A property reader consumes the variant
 * contents, or returns zero to skip the complete (possibly nested) value. */
static int read_dict(sd_bus_message *m, OmarchyDbusEvent *ev, Property read_property)
{
    REQUIRE(bus.message_enter_container(m, 'a', "{sv}"));
    int r;
    while ((r = bus.message_enter_container(m, 'e', "sv")) > 0) {
        const char *key, *sig;
        char type;
        REQUIRE(bus.message_read_basic(m, 's', &key));
        REQUIRE(bus.message_peek_type(m, &type, &sig));
        if (type != 'v' || !sig)
            return -EBADMSG;
        REQUIRE(bus.message_enter_container(m, 'v', sig));
        int used = read_property(m, ev, key, sig);
        TRY(used);
        if (!used)
            REQUIRE(bus.message_skip(m, sig));
        TRY(bus.message_exit_container(m));
        TRY(bus.message_exit_container(m));
    }
    TRY(r);
    return bus.message_exit_container(m);
}

static int hint(sd_bus_message *m, OmarchyDbusEvent *ev, const char *key, const char *sig)
{
    if (!strcmp(key, "urgency") && !strcmp(sig, "y")) {
        uint8_t value;
        REQUIRE(bus.message_read_basic(m, 'y', &value));
        ev->urgency = value;
    } else if (!strcmp(key, "urgency") && !strcmp(sig, "u")) {
        REQUIRE(bus.message_read_basic(m, 'u', &ev->urgency));
    } else if (!strcmp(key, "urgency") && !strcmp(sig, "i")) {
        int32_t value;
        REQUIRE(bus.message_read_basic(m, 'i', &value));
        ev->urgency = (uint32_t)value;
    } else if (!strcmp(key, "desktop-entry") && !strcmp(sig, "s")) {
        TRY(READ_TEXT(m, ev, desktop_entry));
    } else if ((!strcmp(key, "transient") || !strcmp(key, "resident")) && !strcmp(sig, "b")) {
        int value;
        REQUIRE(bus.message_read_basic(m, 'b', &value));
        uint32_t flag = !strcmp(key, "transient") ? OMARCHY_NOTIF_FLAG_TRANSIENT
                                                 : OMARCHY_NOTIF_FLAG_RESIDENT;
        ev->notif_flags = value ? ev->notif_flags | flag : ev->notif_flags & ~flag;
    } else {
        return 0;
    }
    if (ev->urgency > 2)
        ev->urgency = 1;
    return 1;
}

static int read_notify(sd_bus_message *m, OmarchyDbusEvent *ev)
{
    ev->kind = OMARCHY_DBUS_EV_NOTIF_NOTIFY;
    ev->urgency = 1;
    TRY(READ_TEXT(m, ev, app_name));
    REQUIRE(bus.message_read_basic(m, 'u', &ev->replaces_id));
    TRY(READ_TEXT(m, ev, app_icon));
    TRY(READ_TEXT(m, ev, summary));
    TRY(READ_TEXT(m, ev, body));
    REQUIRE(bus.message_enter_container(m, 'a', "s"));
    const char *key, *label;
    int r;
    while ((r = bus.message_read_basic(m, 's', &key)) > 0) {
        r = bus.message_read_basic(m, 's', &label);
        if (r <= 0)
            break;
        if (ev->action_count < OMARCHY_DBUS_MAX_ACTIONS) {
            size_t i = ev->action_count++;
            ev->action_key_lens[i] = copy_text(ev->action_keys[i], sizeof(ev->action_keys[i]), key);
            ev->action_label_lens[i] = copy_text(ev->action_labels[i], sizeof(ev->action_labels[i]), label);
        }
    }
    TRY(r);
    TRY(bus.message_exit_container(m));
    TRY(read_dict(m, ev, hint));
    REQUIRE(bus.message_read_basic(m, 'i', &ev->expire_timeout));
    return 0;
}

static const char introspection[] =
    "<node>"
    "<interface name='" NOTIF "'>"
    "<method name='GetCapabilities'><arg type='as' direction='out'/></method>"
    "<method name='GetServerInformation'>"
    "<arg name='name' type='s' direction='out'/><arg name='vendor' type='s' direction='out'/>"
    "<arg name='version' type='s' direction='out'/><arg name='spec_version' type='s' direction='out'/>"
    "</method>"
    "<method name='Notify'>"
    "<arg name='app_name' type='s' direction='in'/><arg name='replaces_id' type='u' direction='in'/>"
    "<arg name='app_icon' type='s' direction='in'/><arg name='summary' type='s' direction='in'/>"
    "<arg name='body' type='s' direction='in'/><arg name='actions' type='as' direction='in'/>"
    "<arg name='hints' type='a{sv}' direction='in'/><arg name='expire_timeout' type='i' direction='in'/>"
    "<arg name='id' type='u' direction='out'/></method>"
    "<method name='CloseNotification'><arg name='id' type='u' direction='in'/></method>"
    "<signal name='NotificationClosed'><arg name='id' type='u'/><arg name='reason' type='u'/></signal>"
    "<signal name='ActionInvoked'><arg name='id' type='u'/><arg name='action_key' type='s'/></signal>"
    "<signal name='NotificationReplied'><arg name='id' type='u'/><arg name='text' type='s'/></signal>"
    "</interface>"
    "<interface name='" DBUS ".Introspectable'>"
    "<method name='Introspect'><arg name='xml_data' type='s' direction='out'/></method>"
    "</interface></node>";

static int emit(sd_bus *conn, const Command *cmd)
{
    static const char *const signals[] = {"NotificationClosed", "ActionInvoked", "NotificationReplied"};
    sd_bus_message *m = NULL;
    TRY(bus.message_new_signal(conn, &m, NOTIF_PATH, NOTIF, signals[cmd->kind]));
    int r = bus.message_append_basic(m, 'u', &cmd->id);
    if (r >= 0)
        r = cmd->kind == CMD_CLOSED ? bus.message_append_basic(m, 'u', &cmd->value)
                                    : bus.message_append_basic(m, 's', cmd->text);
    if (r >= 0)
        r = bus.send(conn, m, NULL);
    bus.message_unref(m);
    return r;
}

enum { CAPS, INFO, NOTIFY, CLOSE, INTROSPECT };

static int append_reply(sd_bus_message *reply, int method, const OmarchyDbusEvent *ev)
{
    static const char *const caps[] = {
        "body", "body-markup", "actions", "icon-static", "persistence", "inline-reply"
    };
    static const char *const info[] = {"omarchy-shell", "OrchardLinux", "2.0", "1.2"};
    switch (method) {
    case CAPS:
        TRY(bus.message_open_container(reply, 'a', "s"));
        for (size_t i = 0; i < COUNT(caps); ++i)
            TRY(bus.message_append_basic(reply, 's', caps[i]));
        return bus.message_close_container(reply);
    case INFO:
        for (size_t i = 0; i < COUNT(info); ++i)
            TRY(bus.message_append_basic(reply, 's', info[i]));
        return 0;
    case NOTIFY:
        return bus.message_append_basic(reply, 'u', &ev->notif_id);
    case INTROSPECT:
        return bus.message_append_basic(reply, 's', introspection);
    default:
        return 0;
    }
}

static int notification(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)error;
    Worker *w = data;
    int method;
    if (bus.message_is_method_call(m, NOTIF, "Notify") > 0)
        method = NOTIFY;
    else if (bus.message_is_method_call(m, NOTIF, "CloseNotification") > 0)
        method = CLOSE;
    else if (bus.message_is_method_call(m, NOTIF, "GetCapabilities") > 0)
        method = CAPS;
    else if (bus.message_is_method_call(m, NOTIF, "GetServerInformation") > 0)
        method = INFO;
    else if (bus.message_is_method_call(m, DBUS ".Introspectable", "Introspect") > 0)
        method = INTROSPECT;
    else
        return 0;

    const char *sig = method == NOTIFY ? "susssasa{sv}i" : method == CLOSE ? "u" : "";
    if (bus.message_has_signature(m, sig) <= 0)
        return -EINVAL;

    OmarchyDbusEvent ev = {0};
    if (method == NOTIFY) {
        TRY(read_notify(m, &ev));
        ev.notif_id = ev.replaces_id;
        if (!ev.notif_id) {
            ev.notif_id = w->next_id++;
            if (!w->next_id)
                w->next_id = 1;
        }
    } else if (method == CLOSE) {
        ev.kind = OMARCHY_DBUS_EV_NOTIF_CLOSE;
        REQUIRE(bus.message_read_basic(m, 'u', &ev.notif_id));
    }

    sd_bus_message *reply = NULL;
    TRY(bus.message_new_method_return(m, &reply));
    int r = append_reply(reply, method, &ev);
    if (r >= 0)
        r = bus.send(w->user.conn, reply, NULL);
    bus.message_unref(reply);
    TRY(r);
    if (method == CLOSE)
        emit(w->user.conn, &(Command){CMD_CLOSED, ev.notif_id, OMARCHY_NOTIF_CLOSED_API, NULL});
    if (ev.kind)
        push_event(&ev);
    return 1;
}

static int metadata(sd_bus_message *m, OmarchyDbusEvent *ev, const char *key, const char *sig)
{
    if (!strcmp(key, "xesam:title") && !strcmp(sig, "s")) {
        TRY(READ_TEXT(m, ev, media_title));
    } else if (!strcmp(key, "xesam:album") && !strcmp(sig, "s")) {
        TRY(READ_TEXT(m, ev, media_album));
    } else if (!strcmp(key, "xesam:artist") && !strcmp(sig, "s")) {
        TRY(READ_TEXT(m, ev, media_artist));
    } else if (!strcmp(key, "xesam:artist") && !strcmp(sig, "as")) {
        const char *artist;
        int r, first = 1;
        REQUIRE(bus.message_enter_container(m, 'a', "s"));
        while ((r = bus.message_read_basic(m, 's', &artist)) > 0) {
            if (first)
                COPY(ev, media_artist, artist);
            first = 0;
        }
        TRY(r);
        TRY(bus.message_exit_container(m));
    } else {
        return 0;
    }
    return 1;
}

static int player_property(sd_bus_message *m, OmarchyDbusEvent *ev, const char *key, const char *sig)
{
    if (!strcmp(key, "PlaybackStatus") && !strcmp(sig, "s")) {
        const char *status;
        REQUIRE(bus.message_read_basic(m, 's', &status));
        ev->media_status = !strcmp(status, "Playing") ? OMARCHY_MEDIA_STATUS_PLAYING :
                           !strcmp(status, "Paused")  ? OMARCHY_MEDIA_STATUS_PAUSED :
                           !strcmp(status, "Stopped") ? OMARCHY_MEDIA_STATUS_STOPPED :
                                                        OMARCHY_MEDIA_STATUS_NONE;
    } else if (!strcmp(key, "Metadata") && !strcmp(sig, "a{sv}")) {
        /* A new Metadata value replaces the previous track as a unit. */
        COPY(ev, media_title, "");
        COPY(ev, media_artist, "");
        COPY(ev, media_album, "");
        TRY(read_dict(m, ev, metadata));
    } else {
        return 0;
    }
    ev->kind = OMARCHY_DBUS_EV_MEDIA_CHANGED;
    return 1;
}

static int media_changed(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)error;
    Worker *w = data;
    const char *sender = bus.message_get_sender(m);
    if (!sender || bus.message_has_signature(m, "sa{sv}as") <= 0 || bus.message_skip(m, "s") <= 0)
        return 0;
    OmarchyDbusEvent ev = {0};
    if (!strcmp(sender, (const char *)w->media.media_player))
        ev = w->media;
    ev.kind = OMARCHY_DBUS_EV_NONE;
    COPY(&ev, media_player, sender);
    if (read_dict(m, &ev, player_property) >= 0 && ev.kind) {
        w->media = ev;
        push_event(&ev);
    }
    return 0;
}

static int owner_changed(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)error;
    Worker *w = data;
    const char *name, *old_owner, *new_owner;
    if (bus.message_read_basic(m, 's', &name) <= 0 ||
        bus.message_read_basic(m, 's', &old_owner) <= 0 ||
        bus.message_read_basic(m, 's', &new_owner) <= 0)
        return 0;

    if (!strcmp(name, NOTIF)) {
        const char *ours;
        if (bus.get_unique_name(w->user.conn, &ours) >= 0 && !strcmp(old_owner, ours)) {
            pthread_mutex_lock(&lock);
            ready &= ~USER_READY;
            pthread_mutex_unlock(&lock);
        }
    }

    /* Signals carry a unique sender. A player can release its well-known
     * name while keeping the connection (and its unique name) alive. */
    const char *player = (const char *)w->media.media_player;
    if (*player && !*new_owner && (!strcmp(name, player) ||
        (!strncmp(name, MPRIS, sizeof(MPRIS) - 1) && !strcmp(old_owner, player)))) {
        w->media = (OmarchyDbusEvent){.kind = OMARCHY_DBUS_EV_MEDIA_CHANGED};
        push_event(&w->media);
    }
    return 0;
}

static struct {
    const char *rule;
    uint32_t mask;
} hardware[] = {
    {CHANGED "arg0='org.bluez.Adapter1'", OMARCHY_HW_BLUETOOTH},
    {CHANGED "arg0='org.bluez.Device1'", OMARCHY_HW_BLUETOOTH},
    {CHANGED "arg0='org.freedesktop.NetworkManager'", OMARCHY_HW_NETWORK},
    {CHANGED "arg0='org.freedesktop.NetworkManager.Device.Wireless'", OMARCHY_HW_NETWORK},
    {CHANGED "arg0='org.freedesktop.UPower.Device'", OMARCHY_HW_POWER},
    {CHANGED "arg0='org.freedesktop.UPower'", OMARCHY_HW_POWER},
    {CHANGED "arg0='org.freedesktop.UPower.PowerProfiles'", OMARCHY_HW_POWER_PROFILE},
    {CHANGED "arg0='net.hadess.PowerProfiles'", OMARCHY_HW_POWER_PROFILE}
};

static int hardware_changed(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)m;
    (void)error;
    OmarchyDbusEvent ev = {.kind = OMARCHY_DBUS_EV_HW_CHANGED, .hw_mask = *(uint32_t *)data};
    push_event(&ev);
    return 0;
}

/* ListNames goes only to the local bus daemon. Keep the reply alive until
 * the method call has copied its destination, even for long bus names. */
static int first_player(sd_bus *conn, sd_bus_message **reply, const char **dest)
{
    sd_bus_message *call = NULL;
    TRY(bus.message_new_method_call(conn, &call, DBUS, DBUS_PATH, DBUS, "ListNames"));
    int r = bus.call(conn, call, 1000000, NULL, reply);
    bus.message_unref(call);
    TRY(r);
    REQUIRE(bus.message_enter_container(*reply, 'a', "s"));
    while ((r = bus.message_read_basic(*reply, 's', dest)) > 0) {
        if (!strncmp(*dest, MPRIS, sizeof(MPRIS) - 1))
            return 0;
    }
    return r < 0 ? r : -ENOENT;
}

static void send_media(Worker *w, uint32_t cmd)
{
    sd_bus *conn = w->user.conn;
    const char *dest = (const char *)w->media.media_player;
    sd_bus_message *names = NULL, *call = NULL;
    if ((*dest || first_player(conn, &names, &dest) == 0) &&
        bus.message_new_method_call(conn, &call, dest, PLAYER_PATH, PLAYER, methods[cmd]) >= 0 &&
        bus.message_set_expect_reply(call, 0) >= 0)
        bus.send(conn, call, NULL);
    bus.message_unref(call);
    bus.message_unref(names);
}

static int drain_commands(Worker *w)
{
    pthread_mutex_lock(&lock);
    drain_fd(cmd_evfd);
    int stop = stopping;
    size_t count = cmd_count;
    while (count--) {
        Command cmd = commands[cmd_head];
        cmd_head = (cmd_head + 1) % QUEUE_SIZE;
        --cmd_count;
        pthread_mutex_unlock(&lock);
        if (w->user.conn) {
            if (cmd.kind == CMD_MEDIA)
                send_media(w, cmd.value);
            else
                emit(w->user.conn, &cmd);
        }
        free(cmd.text);
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return stop;
}

static int stop_requested(void)
{
    pthread_mutex_lock(&lock);
    int stop = stopping;
    pthread_mutex_unlock(&lock);
    return stop;
}

// Registration can block inside sd-bus even when the peer has accepted
// the socket. Keep a private duplicate only across registration. Stop can
// interrupt the transport without calling into another thread's sd_bus or
// touching a recycled descriptor. The worker still owns all bus cleanup.
static int watch_open(sd_bus *conn)
{
    int fd = bus.get_fd(conn);
    if (fd < 0) return fd;
    pthread_mutex_lock(&lock);
    int r = -ECANCELED;
    if (!stopping) {
        opening_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
        r = opening_fd < 0 ? -errno : 0;
    }
    pthread_mutex_unlock(&lock);
    return r;
}

static void finish_open(void)
{
    pthread_mutex_lock(&lock);
    if (opening_fd >= 0) close(opening_fd);
    opening_fd = -1;
    pthread_mutex_unlock(&lock);
}

static int open_user(Worker *w)
{
    Connection *u = &w->user;
    TRY(bus.default_user(&u->conn));
    if (cancellable_open) TRY(watch_open(u->conn));
    TRY(bus.add_object(u->conn, &u->slots[0], NOTIF_PATH, notification, w));
    TRY(bus.add_match(u->conn, &u->slots[1],
                      CHANGED "path='" PLAYER_PATH "',arg0='" PLAYER "'", media_changed, w));
    TRY(bus.add_match(u->conn, &u->slots[2],
                      "type='signal',sender='" DBUS "',interface='" DBUS "',"
                      "path='" DBUS_PATH "',member='NameOwnerChanged'", owner_changed, w));
    if (stop_requested()) return -ECANCELED;
    int r = bus.request_name(u->conn, NOTIF, 0x3ULL);
    if (r < 0 && !stop_requested())
        r = bus.request_name(u->conn, NOTIF, 0);
    /* MPRIS remains usable when another daemon keeps the name. */
    return r < 0 ? 0 : USER_READY;
}

static int open_system(Connection *s)
{
    _Static_assert(COUNT(hardware) <= COUNT(s->slots), "room for hardware matches");
    TRY(bus.default_system(&s->conn));
    if (cancellable_open) TRY(watch_open(s->conn));
    for (size_t i = 0; i < COUNT(hardware) && !stop_requested(); ++i)
        TRY(bus.add_match(s->conn, &s->slots[i], hardware[i].rule,
                          hardware_changed, &hardware[i].mask));
    return SYSTEM_READY;
}

static void disconnect_bus(Connection *c, int bit)
{
    if (!c->conn)
        return;
    pthread_mutex_lock(&lock);
    ready &= ~bit;
    if (bit == USER_READY)
        user_connected = 0;
    pthread_mutex_unlock(&lock);
    for (size_t i = 0; i < COUNT(c->slots); ++i)
        c->slots[i] = bus.slot_unref(c->slots[i]);
    c->conn = bus.flush_close_unref(c->conn);
}

static int poll_timeout(uint64_t deadline)
{
    if (deadline == UINT64_MAX)
        return -1;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    if (deadline <= now)
        return 0;
    uint64_t us = deadline - now;
    if (us >= (uint64_t)INT32_MAX * 1000)
        return INT32_MAX;
    return (int)((us + 999) / 1000);
}

static int prepare_poll(sd_bus *conn, struct pollfd *pfd, uint64_t *deadline)
{
    int r;
    while ((r = bus.process(conn, NULL)) > 0) {
        pthread_mutex_lock(&lock);
        int stop = stopping;
        pthread_mutex_unlock(&lock);
        if (stop)
            break;
    }
    TRY(r);
    TRY(bus.flush(conn));
    int fd = bus.get_fd(conn);
    TRY(fd);
    int flags = bus.get_events(conn);
    TRY(flags);
    uint64_t timeout = UINT64_MAX;
    TRY(bus.get_timeout(conn, &timeout));
    if (timeout < *deadline)
        *deadline = timeout;
    *pfd = (struct pollfd){.fd = fd, .events = (short)flags};
    return 0;
}

/* The kernel sends a sequence of fields. A final field need not end in NUL. */
uint32_t omarchy_dbus_parse_power_uevent(const uint8_t *buf, size_t len)
{
    if (!buf)
        return 0;
    int power = 0, charger = 0;
    uint32_t edge = 0;
    while (len) {
        const uint8_t *end = memchr(buf, 0, len);
        size_t n = end ? (size_t)(end - buf) : len;
#define FIELD(s) (n == sizeof(s) - 1 && !memcmp(buf, s, sizeof(s) - 1))
        if (FIELD("SUBSYSTEM=power_supply"))
            power = 1;
        else if (FIELD("POWER_SUPPLY_SCOPE=Device"))
            return 0;
        else if (FIELD("POWER_SUPPLY_ONLINE=1"))
            edge = OMARCHY_HW_POWER_ONLINE;
        else if (FIELD("POWER_SUPPLY_ONLINE=0"))
            edge = OMARCHY_HW_POWER_OFFLINE;
        else if (FIELD("POWER_SUPPLY_TYPE=USB") || FIELD("POWER_SUPPLY_TYPE=Mains") ||
                 FIELD("POWER_SUPPLY_TYPE=USB_DCP") || FIELD("POWER_SUPPLY_TYPE=USB_CDP") ||
                 FIELD("POWER_SUPPLY_TYPE=USB_ACA") || FIELD("POWER_SUPPLY_TYPE=USB_PD") ||
                 FIELD("POWER_SUPPLY_TYPE=USB_PD_DRP") || FIELD("POWER_SUPPLY_TYPE=USB_C") ||
                 FIELD("POWER_SUPPLY_TYPE=Wireless") || FIELD("POWER_SUPPLY_TYPE=BrickID"))
            charger = 1;
#undef FIELD
        if (!end)
            break;
        buf = end + 1;
        len -= n + 1;
    }
    return power ? OMARCHY_HW_POWER_FAST | (charger ? edge : 0) : 0;
}

#ifndef SOL_NETLINK
#define SOL_NETLINK 270
#endif
#ifndef NETLINK_NO_ENOBUFS
#define NETLINK_NO_ENOBUFS 5
#endif

static int open_uevents(void)
{
    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (fd < 0)
        return -1;
    int rcvbuf = 262144;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    int no_enobufs = 1;
    (void)setsockopt(fd, SOL_NETLINK, NETLINK_NO_ENOBUFS, &no_enobufs, sizeof(no_enobufs));
    struct sockaddr_nl addr = {.nl_family = AF_NETLINK, .nl_groups = 1};
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void drain_uevents(int fd)
{
    uint8_t buf[4096];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == ENOBUFS) {
                push_event(&(OmarchyDbusEvent){.kind = OMARCHY_DBUS_EV_HW_CHANGED, .hw_mask = OMARCHY_HW_POWER_FAST});
                continue;
            }
            break;
        }
        uint32_t mask = omarchy_dbus_parse_power_uevent(buf, (size_t)n);
        if (mask)
            push_event(&(OmarchyDbusEvent){.kind = OMARCHY_DBUS_EV_HW_CHANGED, .hw_mask = mask});
    }
}

static void *run_worker(void *unused)
{
    (void)unused;
    Worker w = {.next_id = 1};
    int uevent_fd = open_uevents();
    int user = 0, system = 0;
    if (!stop_requested() && load_bus() == 0 && !stop_requested()) {
        user = open_user(&w);
        finish_open();
        if (user < 0)
            disconnect_bus(&w.user, USER_READY);
        if (!stop_requested()) {
            system = open_system(&w.system);
            finish_open();
        }
        if (system < 0)
            disconnect_bus(&w.system, SYSTEM_READY);
    }

    pthread_mutex_lock(&lock);
    ready = (user > 0 ? user : 0) | (system > 0 ? system : 0);
    user_connected = w.user.conn != NULL;
    startup = w.user.conn || w.system.conn || uevent_fd >= 0 ? 1 : -ENOTCONN;
    pthread_cond_signal(&started);
    pthread_mutex_unlock(&lock);

    while (!drain_commands(&w)) {
        struct pollfd fds[4] = {{.fd = cmd_evfd, .events = POLLIN}, {.fd = -1}, {.fd = -1},
                                {.fd = uevent_fd, .events = POLLIN}};
        uint64_t deadline = UINT64_MAX;
        if (w.user.conn && prepare_poll(w.user.conn, &fds[1], &deadline) < 0)
            disconnect_bus(&w.user, USER_READY);
        if (w.system.conn && prepare_poll(w.system.conn, &fds[2], &deadline) < 0)
            disconnect_bus(&w.system, SYSTEM_READY);
        if (!w.user.conn && !w.system.conn && uevent_fd < 0)
            break;
        int r = poll(fds, COUNT(fds), poll_timeout(deadline));
        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (fds[3].revents & POLLIN)
            drain_uevents(uevent_fd);
        if (fds[3].revents & POLLERR) {
            int err = 0;
            socklen_t errlen = sizeof(err);
            (void)getsockopt(uevent_fd, SOL_SOCKET, SO_ERROR, &err, &errlen);
            if (err == ENOBUFS)
                push_event(&(OmarchyDbusEvent){.kind = OMARCHY_DBUS_EV_HW_CHANGED, .hw_mask = OMARCHY_HW_POWER_FAST});
            close(uevent_fd);
            uevent_fd = open_uevents();
        } else if (fds[3].revents & (POLLHUP | POLLNVAL)) {
            close(uevent_fd);
            uevent_fd = open_uevents();
        }
    }
    if (uevent_fd >= 0)
        close(uevent_fd);
    disconnect_bus(&w.user, USER_READY);
    disconnect_bus(&w.system, SYSTEM_READY);
    return NULL;
}

/* Called under lifecycle after the worker exits, including failed startups. */
static void reset_state(void)
{
    if (joinable) {
        pthread_join(worker, NULL);
        joinable = 0;
    }
    pthread_mutex_lock(&lock);
    if (out_evfd >= 0)
        close(out_evfd);
    if (cmd_evfd >= 0)
        close(cmd_evfd);
    out_evfd = cmd_evfd = -1;
    for (size_t i = 0; i < cmd_count; ++i)
        free(commands[(cmd_head + i) % QUEUE_SIZE].text);
    ev_head = ev_count = cmd_head = cmd_count = 0;
    startup = stopping = ready = user_connected = 0;
    pthread_mutex_unlock(&lock);
    if (library) {
        dlclose(library);
        library = NULL;
    }
}

static int32_t start_worker(int wait_ready)
{
    pthread_mutex_lock(&lifecycle);
    pthread_mutex_lock(&lock);
    int r = 0;
    if (!joinable) {
        out_evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (out_evfd >= 0)
            cmd_evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (cmd_evfd < 0) {
            r = -errno;
        } else {
            cancellable_open = !wait_ready;
            r = -pthread_create(&worker, NULL, run_worker, NULL);
            if (!r) joinable = 1;
        }
    }
    if (!r && wait_ready) {
        while (!startup)
            pthread_cond_wait(&started, &lock);
        if (startup < 0) r = startup;
    }
    pthread_mutex_unlock(&lock);
    if (r < 0)
        reset_state();
    pthread_mutex_unlock(&lifecycle);
    return r;
}

int32_t omarchy_dbus_start(void) { return start_worker(1); }
int32_t omarchy_dbus_start_async(void) { return start_worker(0); }

void omarchy_dbus_stop(void)
{
    pthread_mutex_lock(&lifecycle);
    if (joinable) {
        pthread_mutex_lock(&lock);
        stopping = 1;
        if (opening_fd >= 0) shutdown(opening_fd, SHUT_RDWR);
        wake_fd(cmd_evfd);
        pthread_mutex_unlock(&lock);
        reset_state();
    }
    pthread_mutex_unlock(&lifecycle);
}

int32_t omarchy_dbus_poll_event_bytes(uint8_t *out_buf, size_t out_len)
{
    OmarchyDbusEvent event;
    if (!out_buf || out_len < sizeof event) return -EINVAL;
    int32_t result = omarchy_dbus_poll_event(&event);
    if (result == 1) memcpy(out_buf, &event, sizeof event);
    return result;
}

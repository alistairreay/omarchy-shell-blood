#ifndef OMARCHY_DBUS_SHIM_H
#define OMARCHY_DBUS_SHIM_H

#include <stddef.h>
#include <stdint.h>

enum {
    OMARCHY_DBUS_EV_NONE = 0,
    OMARCHY_DBUS_EV_NOTIF_NOTIFY = 1,
    OMARCHY_DBUS_EV_NOTIF_CLOSE = 2,
    OMARCHY_DBUS_EV_HW_CHANGED = 3,
    OMARCHY_DBUS_EV_MEDIA_CHANGED = 4,
    OMARCHY_DBUS_MAX_ACTIONS = 8
};

enum {
    OMARCHY_HW_BLUETOOTH = 1u << 0,
    OMARCHY_HW_NETWORK   = 1u << 1,
    OMARCHY_HW_POWER     = 1u << 2,
    OMARCHY_HW_POWER_FAST    = 1u << 3,
    OMARCHY_HW_POWER_ONLINE  = 1u << 4,
    OMARCHY_HW_POWER_OFFLINE = 1u << 5,
    OMARCHY_HW_POWER_PROFILE = 1u << 6
};

uint32_t omarchy_dbus_parse_power_uevent(const uint8_t *buf, size_t len);

enum {
    OMARCHY_MEDIA_STATUS_NONE    = 0,
    OMARCHY_MEDIA_STATUS_STOPPED = 1,
    OMARCHY_MEDIA_STATUS_PAUSED  = 2,
    OMARCHY_MEDIA_STATUS_PLAYING = 3
};

enum {
    OMARCHY_MEDIA_CMD_PLAY_PAUSE = 1,
    OMARCHY_MEDIA_CMD_NEXT       = 2,
    OMARCHY_MEDIA_CMD_PREV       = 3,
    OMARCHY_MEDIA_CMD_PLAY       = 4,
    OMARCHY_MEDIA_CMD_PAUSE      = 5
};

enum {
    OMARCHY_NOTIF_FLAG_TRANSIENT = 1u << 0,
    OMARCHY_NOTIF_FLAG_RESIDENT  = 1u << 1
};

enum {
    OMARCHY_NOTIF_CLOSED_EXPIRED   = 1,
    OMARCHY_NOTIF_CLOSED_DISMISSED = 2,
    OMARCHY_NOTIF_CLOSED_API       = 3,
    OMARCHY_NOTIF_CLOSED_UNDEFINED = 4
};

/* Blood reads each UTF-8 buffer up to its byte length, excluding the NUL. */
typedef struct OmarchyDbusEvent {
    uint32_t kind;
    uint32_t notif_id;
    uint32_t replaces_id;
    int32_t  expire_timeout;
    uint32_t urgency;
    uint32_t notif_flags;
    uint32_t action_count;
    uint32_t hw_mask;
    uint32_t media_status;
    uint32_t reserved;
    uint8_t  app_name[128];
    uint32_t app_name_len;
    uint8_t  app_icon[128];
    uint32_t app_icon_len;
    uint8_t  desktop_entry[128];
    uint32_t desktop_entry_len;
    uint8_t  summary[256];
    uint32_t summary_len;
    uint8_t  body[1024];
    uint32_t body_len;
    uint8_t  action_keys[OMARCHY_DBUS_MAX_ACTIONS][64];
    uint32_t action_key_lens[OMARCHY_DBUS_MAX_ACTIONS];
    uint8_t  action_labels[OMARCHY_DBUS_MAX_ACTIONS][128];
    uint32_t action_label_lens[OMARCHY_DBUS_MAX_ACTIONS];
    uint8_t  media_player[128];
    uint32_t media_player_len;
    uint8_t  media_title[256];
    uint32_t media_title_len;
    uint8_t  media_artist[256];
    uint32_t media_artist_len;
    uint8_t  media_album[256];
    uint32_t media_album_len;
} OmarchyDbusEvent;

_Static_assert(sizeof(OmarchyDbusEvent) == 4236, "Blood D-Bus event size");
#define OMARCHY_DBUS_OFFSET(field, n) \
    _Static_assert(offsetof(OmarchyDbusEvent, field) == (n), "Blood offset of " #field)
OMARCHY_DBUS_OFFSET(kind, 0);
OMARCHY_DBUS_OFFSET(notif_id, 4);
OMARCHY_DBUS_OFFSET(replaces_id, 8);
OMARCHY_DBUS_OFFSET(expire_timeout, 12);
OMARCHY_DBUS_OFFSET(urgency, 16);
OMARCHY_DBUS_OFFSET(notif_flags, 20);
OMARCHY_DBUS_OFFSET(action_count, 24);
OMARCHY_DBUS_OFFSET(hw_mask, 28);
OMARCHY_DBUS_OFFSET(media_status, 32);
OMARCHY_DBUS_OFFSET(reserved, 36);
OMARCHY_DBUS_OFFSET(app_name, 40);
OMARCHY_DBUS_OFFSET(app_name_len, 168);
OMARCHY_DBUS_OFFSET(app_icon, 172);
OMARCHY_DBUS_OFFSET(app_icon_len, 300);
OMARCHY_DBUS_OFFSET(desktop_entry, 304);
OMARCHY_DBUS_OFFSET(desktop_entry_len, 432);
OMARCHY_DBUS_OFFSET(summary, 436);
OMARCHY_DBUS_OFFSET(summary_len, 692);
OMARCHY_DBUS_OFFSET(body, 696);
OMARCHY_DBUS_OFFSET(body_len, 1720);
OMARCHY_DBUS_OFFSET(action_keys, 1724);
OMARCHY_DBUS_OFFSET(action_key_lens, 2236);
OMARCHY_DBUS_OFFSET(action_labels, 2268);
OMARCHY_DBUS_OFFSET(action_label_lens, 3292);
OMARCHY_DBUS_OFFSET(media_player, 3324);
OMARCHY_DBUS_OFFSET(media_player_len, 3452);
OMARCHY_DBUS_OFFSET(media_title, 3456);
OMARCHY_DBUS_OFFSET(media_title_len, 3712);
OMARCHY_DBUS_OFFSET(media_artist, 3716);
OMARCHY_DBUS_OFFSET(media_artist_len, 3972);
OMARCHY_DBUS_OFFSET(media_album, 3976);
OMARCHY_DBUS_OFFSET(media_album_len, 4232);
#undef OMARCHY_DBUS_OFFSET

/* Start and command submission return 0 on success or a negative errno.
 * Ready bits are 1 for Notifications ownership and 2 for system monitoring.
 * The fd is borrowed until stop. Drain it before polling events to exhaustion.
 * Poll returns 1 for an event, 0 if empty, or a negative errno on error. */
int32_t omarchy_dbus_start(void);
int32_t omarchy_dbus_start_async(void);
void    omarchy_dbus_stop(void);
int32_t omarchy_dbus_fd(void);
void    omarchy_dbus_drain_fd(void);
int32_t omarchy_dbus_is_ready(void);
int32_t omarchy_dbus_poll_event(OmarchyDbusEvent *out_ev);

int32_t omarchy_dbus_notif_closed(uint32_t id, uint32_t reason);
int32_t omarchy_dbus_notif_action(uint32_t id, const uint8_t *action_key, size_t action_key_len);
int32_t omarchy_dbus_notif_reply(uint32_t id, const uint8_t *text, size_t text_len);
int32_t omarchy_dbus_media_cmd(uint32_t cmd);

#endif

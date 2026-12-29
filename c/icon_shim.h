#ifndef OMARCHY_ICON_SHIM_H
#define OMARCHY_ICON_SHIM_H

#include <stddef.h>
#include <stdint.h>

enum {
    OMARCHY_ICON_SRC_NONE = 0,
    OMARCHY_ICON_SRC_CACHE_EXACT = 1,
    OMARCHY_ICON_SRC_CACHE_SIMPLE = 2,
    OMARCHY_ICON_SRC_PNG = 3,
    OMARCHY_ICON_SRC_SVG = 4
};

typedef struct OmarchyIconInfo {
    uint32_t width;
    uint32_t height;
    uint32_t source_kind;
    uint32_t cache_hit;
    uint32_t cache_written;
    uint32_t reserved;
} OmarchyIconInfo;

_Static_assert(sizeof(OmarchyIconInfo) == 24, "Blood icon info size");
_Static_assert(offsetof(OmarchyIconInfo, width) == 0, "width offset");
_Static_assert(offsetof(OmarchyIconInfo, height) == 4, "height offset");
_Static_assert(offsetof(OmarchyIconInfo, source_kind) == 8, "source_kind offset");
_Static_assert(offsetof(OmarchyIconInfo, cache_hit) == 12, "cache_hit offset");
_Static_assert(offsetof(OmarchyIconInfo, cache_written) == 16, "cache_written offset");
_Static_assert(offsetof(OmarchyIconInfo, reserved) == 20, "reserved offset");

/* Input slices need no terminator. NULL is valid for an empty slice.
 * Image calls return 1 for a straight RGBA8888 square, 0 on a miss or
 * decoder failure, and -EINVAL for invalid arguments. Size range is 1..1024.
 * out_info is optional and cleared on failure. */
int32_t omarchy_icon_load_rgba(
    const uint8_t *icon_name, size_t icon_name_len,
    const uint8_t *desktop_id, size_t desktop_id_len,
    uint32_t desired_px,
    const uint8_t *theme_icon_dir, size_t theme_icon_dir_len,
    const uint8_t *cache_dir, size_t cache_dir_len,
    uint8_t *out_rgba, size_t out_rgba_len,
    OmarchyIconInfo *out_info);

/* Returns a path byte count, 0 for a miss, -EINVAL or -ENOSPC on error.
 * Path and hex outputs add a trailing NUL if there is spare capacity. */
int32_t omarchy_icon_resolve_path(
    const uint8_t *icon_name, size_t icon_name_len,
    const uint8_t *desktop_id, size_t desktop_id_len,
    const uint8_t *theme_icon_dir, size_t theme_icon_dir_len,
    uint8_t *out_path, size_t out_path_cap);

int32_t omarchy_icon_decode_png_rgba(
    const uint8_t *path, size_t path_len,
    uint32_t desired_px,
    uint8_t *out_rgba, size_t out_rgba_len);

int32_t omarchy_icon_rasterize_svg_rgba(
    const uint8_t *path, size_t path_len,
    uint32_t desired_px,
    uint8_t *out_rgba, size_t out_rgba_len);

/* Returns 64 lowercase hex bytes, or -EINVAL for invalid arguments. */
int32_t omarchy_icon_sha256_hex(
    const uint8_t *data, size_t len,
    uint8_t *out_hex, size_t out_hex_cap);

#endif

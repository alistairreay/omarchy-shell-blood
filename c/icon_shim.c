#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64

#include "icon_shim.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define MAX_PX 1024u

/* FIPS 180-4. The cache hashes the canonical path bytes without a newline. */
static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_block(uint32_t state[8], const uint8_t block[64])
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
        0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    uint32_t w[64];
    for (unsigned i = 0; i < 16; ++i)
        w[i] = read_be32(block + 4 * i);
    for (unsigned i = 16; i < 64; ++i) {
        uint32_t x = w[i - 15], y = w[i - 2];
        uint32_t s0 = rotr(x, 7) ^ rotr(x, 18) ^ (x >> 3);
        uint32_t s1 = rotr(y, 17) ^ rotr(y, 19) ^ (y >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t t1 = h + s1 + ((e & f) ^ (~e & g)) + k[i] + w[i];
        uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

int32_t omarchy_icon_sha256_hex(const uint8_t *data, size_t len,
                               uint8_t *out_hex, size_t out_hex_cap)
{
    if ((!data && len) || !out_hex || out_hex_cap < 64)
        return -EINVAL;

    uint32_t state[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };
    uint64_t bits = (uint64_t)len * 8;
    while (len >= 64) {
        sha256_block(state, data);
        data += 64;
        len -= 64;
    }
    uint8_t tail[128] = {0};
    size_t padded = len < 56 ? 64 : 128;
    if (len)
        memcpy(tail, data, len);
    tail[len] = 0x80;
    for (unsigned i = 0; i < 8; ++i)
        tail[padded - 1 - i] = (uint8_t)(bits >> (8 * i));
    sha256_block(state, tail);
    if (padded == 128)
        sha256_block(state, tail + 64);

    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 64; ++i)
        out_hex[i] = hex[(state[i / 8] >> (28 - 4 * (i % 8))) & 15];
    if (out_hex_cap > 64)
        out_hex[64] = 0;
    return 64;
}

static int copy_slice(char dst[PATH_MAX], const uint8_t *ptr, size_t len)
{
    if (!ptr || !len || len >= PATH_MAX || memchr(ptr, 0, len))
        return 0;
    memcpy(dst, ptr, len);
    dst[len] = 0;
    return 1;
}

static int fits(int n)
{
    return n > 0 && n < PATH_MAX;
}

static int xdg_path(char *out, const char *key, const char *fallback, const char *suffix)
{
    const char *base = getenv(key);
    if (base && *base)
        return fits(snprintf(out, PATH_MAX, "%s/%s", base, suffix));
    base = getenv("HOME");
    return base && *base &&
           fits(snprintf(out, PATH_MAX, "%s/%s/%s", base, fallback, suffix));
}

static int regular_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, R_OK) == 0;
}

static int ends_with(const char *s, const char *suffix)
{
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && strcasecmp(s + n - k, suffix) == 0;
}

static int safe_name(const char *name)
{
    return *name && !strchr(name, '/') && !strstr(name, "..");
}

static int try_icon(char *out, const char *dir, const char *name, const char *ext)
{
    return fits(snprintf(out, PATH_MAX, "%s/%s.%s", dir, name, ext)) && regular_file(out);
}

static int try_both(char *out, const char *dir, const char *name)
{
    return try_icon(out, dir, name, "svg") || try_icon(out, dir, name, "png");
}

static int dir_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int search_tree(char *out, const char *base, const char *name,
                       const char *const *outer, size_t n_outer,
                       const char *const *inner, size_t n_inner, const char *ext)
{
    char dir[PATH_MAX], parent[PATH_MAX];
    if (!dir_exists(base)) return 0;
    for (size_t i = 0; i < n_outer; ++i) {
        if (!fits(snprintf(parent, sizeof(parent), "%s/%s", base, outer[i])) ||
            !dir_exists(parent)) continue;
        for (size_t j = 0; j < n_inner; ++j) {
            if (!fits(snprintf(dir, sizeof(dir), "%s/%s", parent, inner[j])))
                continue;
            if (ext ? try_icon(out, dir, name, ext) : try_both(out, dir, name))
                return 1;
        }
    }
    return 0;
}

static int find_named(char *out, const char *name)
{
    static const char *const sizes[] = {
        "256x256", "192x192", "128x128", "96x96", "64x64", "48x48", "32x32"
    };
    static const char *const hicolor[] = {"apps", "devices", "places", "categories"};
    static const char *const scalable[] = {"scalable"};
    static const char *const breeze[] = {"apps", "places", "preferences", "categories", "devices"};
    static const char *const breeze_sizes[] = {"64", "48", "32", "scalable"};
    static const char *const adwaita[] = {"apps", "places", "devices", "categories", "legacy"};
    static const char *const adwaita_sizes[] = {
        "scalable", "256x256", "128x128", "96x96", "64x64", "48x48"
    };
    static const char *const legacy[] = {"apps", "legacy", "places", "devices", "categories"};
    static const char *const legacy_sizes[] = {"48x48", "32x32", "scalable"};

    char icons[PATH_MAX], user[PATH_MAX];
    if (xdg_path(icons, "XDG_DATA_HOME", ".local/share", "icons")) {
        /* User hicolor searches only apps and stops at 48x48. */
        if (fits(snprintf(user, sizeof(user), "%s/hicolor", icons)) &&
            (search_tree(out, user, name, scalable, 1, hicolor, 1, "svg") ||
             search_tree(out, user, name, sizes, COUNT(sizes) - 1, hicolor, 1, "png")))
            return 1;
        if (try_both(out, icons, name))
            return 1;
    }

    const char *system = "/usr/share/icons/hicolor";
    return search_tree(out, system, name, scalable, 1, hicolor, COUNT(hicolor), "svg") ||
           search_tree(out, system, name, sizes, COUNT(sizes), hicolor, COUNT(hicolor), "png") ||
           search_tree(out, "/usr/share/icons/breeze-dark", name,
                       breeze, COUNT(breeze), breeze_sizes, COUNT(breeze_sizes), NULL) ||
           search_tree(out, "/usr/share/icons/Adwaita", name,
                       adwaita_sizes, COUNT(adwaita_sizes), adwaita, COUNT(adwaita), NULL) ||
           search_tree(out, "/usr/share/icons/AdwaitaLegacy", name,
                       legacy_sizes, COUNT(legacy_sizes), legacy, COUNT(legacy), NULL) ||
           try_both(out, "/usr/share/pixmaps", name);
}

static int lookup(char *out, char *name, const char *theme)
{
    if (strncmp(name, "file://", 7) == 0) {
        name += 7;
        if (*name != '/')
            return 0;
    }
    int suffix = ends_with(name, ".svg") || ends_with(name, ".png");
    if (*name == '/') {
        if (theme || !suffix || !regular_file(name))
            return 0;
        strcpy(out, name);
        return 1;
    }
    if (!safe_name(name))
        return 0;
    if (suffix)
        name[strlen(name) - 4] = 0;
    return *name && (theme ? try_both(out, theme, name) : find_named(out, name));
}

static int desktop_name(char *out, const uint8_t *ptr, size_t len)
{
    if (!copy_slice(out, ptr, len))
        return 0;
    if (*out != '/' && strncmp(out, "file://", 7) && !safe_name(out))
        return 0;
    if (ends_with(out, ".desktop"))
        out[strlen(out) - 8] = 0;
    return *out != 0;
}

int32_t omarchy_icon_resolve_path(
    const uint8_t *icon_name, size_t icon_name_len,
    const uint8_t *desktop_id, size_t desktop_id_len,
    const uint8_t *theme_icon_dir, size_t theme_icon_dir_len,
    uint8_t *out_path, size_t out_path_cap)
{
    if ((!icon_name && icon_name_len) || (!desktop_id && desktop_id_len) ||
        (!theme_icon_dir && theme_icon_dir_len) || !out_path || !out_path_cap)
        return -EINVAL;

    char theme[PATH_MAX], name[PATH_MAX], path[PATH_MAX];
    int have_theme = theme_icon_dir_len
        ? copy_slice(theme, theme_icon_dir, theme_icon_dir_len)
        : xdg_path(theme, "XDG_STATE_HOME", ".local/state", "omarchy/current/icons");
    // Exhaust both theme names before consulting any unthemed tree.
    for (const char *dir = have_theme && dir_exists(theme) ? theme : NULL; ; dir = NULL) {
        if (copy_slice(name, icon_name, icon_name_len) && lookup(path, name, dir))
            break;
        if (desktop_name(name, desktop_id, desktop_id_len) &&
            (strlen(name) != icon_name_len || memcmp(name, icon_name, icon_name_len)) &&
            lookup(path, name, dir))
            break;
        if (!dir)
            return 0;
    }

    size_t len = strlen(path);
    if (len > out_path_cap)
        return -ENOSPC;
    memcpy(out_path, path, len);
    if (out_path_cap > len)
        out_path[len] = 0;
    return (int32_t)len;
}

static int valid_output(uint32_t px, const uint8_t *out, size_t len)
{
    return px && px <= MAX_PX && out && len >= (size_t)px * px * 4;
}

/* libpng16 simplified API. Keep the read and write capabilities independent. */
enum { PNG_IMAGE_VERSION = 1, PNG_FORMAT_RGBA = 3 };
typedef struct {
    void *opaque;
    uint32_t version, width, height, format, flags, colormap_entries;
    uint32_t warning_or_error;
    char message[64];
} PngImage;

_Static_assert(offsetof(PngImage, version) == sizeof(void *), "png_image.version");
_Static_assert(offsetof(PngImage, message) == sizeof(void *) + 28, "png_image.message");
_Static_assert(sizeof(PngImage) == (sizeof(void *) == 8 ? 104 : 96), "png_image size");

static struct {
    void *lib;
    int (*begin)(PngImage *, const void *, size_t);
    int (*finish)(PngImage *, const void *, void *, int32_t, void *);
    void (*release)(PngImage *);
    int (*write)(PngImage *, const char *, int, const void *, int32_t, const void *);
} png;
static pthread_once_t png_once = PTHREAD_ONCE_INIT;

static void init_png(void)
{
    png.lib = dlopen("libpng16.so.16", RTLD_NOW | RTLD_LOCAL);
    if (!png.lib)
        return;
    png.begin = dlsym(png.lib, "png_image_begin_read_from_memory");
    png.finish = dlsym(png.lib, "png_image_finish_read");
    png.release = dlsym(png.lib, "png_image_free");
    png.write = dlsym(png.lib, "png_image_write_to_file");
}

/* Integer weights for one axis. A box spans source pixels in units of
 * 1/dst. A bilinear sample straddles two pixel centers in units of 1/(2*dst). */
typedef struct {
    uint32_t first, last, left, right, interior;
} Span;

static Span sample_span(uint32_t i, uint32_t src, uint32_t dst)
{
    if (src >= dst) {
        uint64_t start = (uint64_t)i * src, end = start + src;
        uint32_t first = start / dst, last = (end - 1) / dst;
        return (Span){first, last, dst - start % dst, 1 + (end - 1) % dst, dst};
    }

    int32_t pos = (int32_t)((2 * i + 1) * src) - (int32_t)dst;
    uint32_t den = 2 * dst;
    if (pos <= 0)
        return (Span){0, 0, den, 0, 0};
    uint32_t first = (uint32_t)pos / den, frac = (uint32_t)pos % den;
    if (first >= src - 1)
        return (Span){src - 1, src - 1, den, 0, 0};
    return (Span){first, first + 1, den - frac, frac, 0};
}

static uint32_t weight(Span s, uint32_t i)
{
    return i == s.first ? s.left : i == s.last ? s.right : s.interior;
}

static void resample(const uint8_t *src, uint32_t w, uint32_t h, uint32_t px, uint8_t *out)
{
    uint32_t longest = w > h ? w : h;
    uint32_t dw = ((uint64_t)w * px + longest / 2) / longest;
    uint32_t dh = ((uint64_t)h * px + longest / 2) / longest;
    if (!dw)
        dw = 1;
    if (!dh)
        dh = 1;
    uint32_t x0 = (px - dw) / 2, y0 = (px - dh) / 2;
    memset(out, 0, (size_t)px * px * 4);

    for (uint32_t y = 0; y < dh; ++y) {
        Span ys = sample_span(y, h, dh);
        for (uint32_t x = 0; x < dw; ++x) {
            Span xs = sample_span(x, w, dw);
            uint64_t sum = 0, alpha = 0, red = 0, green = 0, blue = 0;
            for (uint32_t j = ys.first; j <= ys.last; ++j) {
                const uint8_t *row = src + (size_t)4 * j * w;
                uint64_t wy = weight(ys, j);
                for (uint32_t i = xs.first; i <= xs.last; ++i) {
                    const uint8_t *p = row + 4 * i;
                    uint64_t area = wy * weight(xs, i);
                    uint64_t a = area * p[3];
                    sum += area;
                    alpha += a;
                    red += a * p[0];
                    green += a * p[1];
                    blue += a * p[2];
                }
            }
            uint8_t *p = out + 4 * ((y + y0) * px + x + x0);
            p[3] = (uint8_t)((alpha + sum / 2) / sum);
            if (p[3]) {
                p[0] = (uint8_t)((red + alpha / 2) / alpha);
                p[1] = (uint8_t)((green + alpha / 2) / alpha);
                p[2] = (uint8_t)((blue + alpha / 2) / alpha);
            }
        }
    }
}

/* The simplified reader can finish after IDAT, even with a truncated IEND. */
static int complete_png(const uint8_t *data, size_t len)
{
    for (size_t offset = 8; offset + 12 <= len; ) {
        size_t n = read_be32(data + offset);
        if (n > len - offset - 12)
            return 0;
        if (!memcmp(data + offset + 4, "IEND", 4))
            return n == 0;
        offset += n + 12;
    }
    return 0;
}

static int decode_png(const char *path, uint32_t px, uint8_t *out, int *resized)
{
    pthread_once(&png_once, init_png);
    if (!png.begin || !png.finish || !png.release)
        return 0;

    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return 0;

    int ok = 0;
    struct stat st;
    uint8_t *data = NULL, *pixels = NULL;
    PngImage img = {.version = PNG_IMAGE_VERSION};
    /* Bound both compressed bytes and expanded pixels before allocating. */
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        st.st_size > 64 * 1024 * 1024)
        goto done;
    size_t len = (size_t)st.st_size;
    data = malloc(len);
    if (!data)
        goto done;
    for (size_t pos = 0; pos < len; ) {
        ssize_t n = read(fd, data + pos, len - pos);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            goto done;
        pos += (size_t)n;
    }
    if (!complete_png(data, len) || !png.begin(&img, data, len))
        goto done;

    uint32_t w = img.width, h = img.height;
    if (!w || !h || (uint64_t)w * h > 64 * 1024 * 1024)
        goto done;
    img.format = PNG_FORMAT_RGBA;
    if (w != px || h != px) {
        pixels = malloc((size_t)w * h * 4);
        if (!pixels)
            goto done;
    }
    if (!png.finish(&img, NULL, pixels ? pixels : out, 0, NULL))
        goto done;
    if (pixels)
        resample(pixels, w, h, px, out);
    if (resized)
        *resized = pixels != NULL;
    ok = 1;

done:
    png.release(&img);
    free(pixels);
    free(data);
    close(fd);
    return ok;
}

int32_t omarchy_icon_decode_png_rgba(
    const uint8_t *path, size_t path_len, uint32_t desired_px,
    uint8_t *out_rgba, size_t out_rgba_len)
{
    if ((!path && path_len) || !valid_output(desired_px, out_rgba, out_rgba_len))
        return -EINVAL;
    char file[PATH_MAX];
    return copy_slice(file, path, path_len) && decode_png(file, desired_px, out_rgba, NULL);
}

/* GObject registers process-global types. Retain all three handles for
 * the process lifetime, including on partial initialization. */
typedef struct RsvgHandle RsvgHandle;
typedef struct CairoSurface CairoSurface;
typedef struct Cairo Cairo;
typedef struct GError GError;
typedef struct { double x, y, width, height; } RsvgRectangle;
typedef struct { int width, height; double em, ex; } RsvgDimensionData;

_Static_assert(sizeof(RsvgRectangle) == 32 && offsetof(RsvgRectangle, width) == 16,
               "RsvgRectangle ABI");
_Static_assert(sizeof(RsvgDimensionData) == 24 && offsetof(RsvgDimensionData, em) == 8,
               "RsvgDimensionData ABI");

enum { CAIRO_FORMAT_ARGB32 = 0 };
static struct {
    void *rsvg, *cairo, *gobject;
    RsvgHandle *(*open)(const char *, GError **);
    int (*render)(RsvgHandle *, Cairo *, const RsvgRectangle *, GError **);
    int (*render_old)(RsvgHandle *, Cairo *);
    void (*dimensions)(RsvgHandle *, RsvgDimensionData *);
    CairoSurface *(*surface_create)(int, int, int);
    int (*surface_status)(CairoSurface *);
    Cairo *(*create)(CairoSurface *);
    int (*status)(Cairo *);
    void (*translate)(Cairo *, double, double);
    void (*scale)(Cairo *, double, double);
    void (*flush)(CairoSurface *);
    unsigned char *(*data)(CairoSurface *);
    int (*stride)(CairoSurface *);
    void (*destroy)(Cairo *);
    void (*surface_destroy)(CairoSurface *);
    void (*unref)(void *);
    int ready;
} svg;
static pthread_once_t svg_once = PTHREAD_ONCE_INIT;

static void init_svg(void)
{
    svg.rsvg = dlopen("librsvg-2.so.2", RTLD_NOW | RTLD_LOCAL);
    svg.cairo = dlopen("libcairo.so.2", RTLD_NOW | RTLD_LOCAL);
    svg.gobject = dlopen("libgobject-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!svg.rsvg || !svg.cairo || !svg.gobject)
        return;

    svg.open = dlsym(svg.rsvg, "rsvg_handle_new_from_file");
    svg.render = dlsym(svg.rsvg, "rsvg_handle_render_document");
    if (!svg.render) {
        svg.render_old = dlsym(svg.rsvg, "rsvg_handle_render_cairo");
        svg.dimensions = dlsym(svg.rsvg, "rsvg_handle_get_dimensions");
        svg.translate = dlsym(svg.cairo, "cairo_translate");
        svg.scale = dlsym(svg.cairo, "cairo_scale");
        if (!svg.render_old || !svg.dimensions || !svg.translate || !svg.scale)
            return;
    }
    svg.surface_create = dlsym(svg.cairo, "cairo_image_surface_create");
    svg.surface_status = dlsym(svg.cairo, "cairo_surface_status");
    svg.create = dlsym(svg.cairo, "cairo_create");
    svg.status = dlsym(svg.cairo, "cairo_status");
    svg.flush = dlsym(svg.cairo, "cairo_surface_flush");
    svg.data = dlsym(svg.cairo, "cairo_image_surface_get_data");
    svg.stride = dlsym(svg.cairo, "cairo_image_surface_get_stride");
    svg.destroy = dlsym(svg.cairo, "cairo_destroy");
    svg.surface_destroy = dlsym(svg.cairo, "cairo_surface_destroy");
    svg.unref = dlsym(svg.gobject, "g_object_unref");
    svg.ready = svg.open && svg.surface_create && svg.surface_status && svg.create &&
                svg.status && svg.flush && svg.data && svg.stride && svg.destroy &&
                svg.surface_destroy && svg.unref;
}

static int render_document(RsvgHandle *handle, Cairo *cr, uint32_t px)
{
    if (svg.render) {
        RsvgRectangle viewport = {0.0, 0.0, (double)px, (double)px};
        return svg.render(handle, cr, &viewport, NULL);
    }
    RsvgDimensionData dim = {0};
    svg.dimensions(handle, &dim);
    if (dim.width <= 0 || dim.height <= 0)
        return 0;
    double scale = (double)px / (dim.width > dim.height ? dim.width : dim.height);
    svg.translate(cr, (px - scale * dim.width) / 2, (px - scale * dim.height) / 2);
    svg.scale(cr, scale, scale);
    return svg.render_old(handle, cr);
}

static uint8_t straight_channel(uint32_t pm, uint32_t a)
{
    if (!a)
        return 0;
    if (a == 255)
        return (uint8_t)pm;
    uint32_t c = (pm * 255 + a / 2) / a;
    return c > 255 ? 255 : (uint8_t)c;
}

static int rasterize_svg(const char *path, uint32_t px, uint8_t *out)
{
    pthread_once(&svg_once, init_svg);
    if (!svg.ready || !regular_file(path))
        return 0;

    RsvgHandle *handle = svg.open(path, NULL);
    if (!handle)
        return 0;
    int ok = 0;
    Cairo *cr = NULL;
    CairoSurface *surface = svg.surface_create(CAIRO_FORMAT_ARGB32, (int)px, (int)px);
    if (!surface || svg.surface_status(surface))
        goto done;
    cr = svg.create(surface);
    if (!cr || svg.status(cr) || !render_document(handle, cr, px) || svg.status(cr))
        goto done;

    svg.flush(surface);
    const uint8_t *data = svg.data(surface);
    int stride = svg.stride(surface);
    if (svg.surface_status(surface) || !data || stride < (int)px * 4)
        goto done;
    for (uint32_t y = 0; y < px; ++y) {
        const uint8_t *row = data + (size_t)y * stride;
        for (uint32_t x = 0; x < px; ++x) {
            uint32_t argb;
            memcpy(&argb, row + 4 * x, sizeof(argb));
            uint32_t a = argb >> 24;
            *out++ = straight_channel((argb >> 16) & 255, a);
            *out++ = straight_channel((argb >> 8) & 255, a);
            *out++ = straight_channel(argb & 255, a);
            *out++ = (uint8_t)a;
        }
    }
    ok = 1;

done:
    if (cr)
        svg.destroy(cr);
    if (surface)
        svg.surface_destroy(surface);
    svg.unref(handle);
    return ok;
}

int32_t omarchy_icon_rasterize_svg_rgba(
    const uint8_t *path, size_t path_len, uint32_t desired_px,
    uint8_t *out_rgba, size_t out_rgba_len)
{
    if ((!path && path_len) || !valid_output(desired_px, out_rgba, out_rgba_len))
        return -EINVAL;
    char file[PATH_MAX];
    return copy_slice(file, path, path_len) && rasterize_svg(file, desired_px, out_rgba);
}

static int exact_path(char *out, const char *dir, const char *source, uint32_t px)
{
    char *canonical = realpath(source, NULL);
    if (!canonical)
        return 0;
    struct stat st;
    uint8_t hex[65];
    int ok = stat(canonical, &st) == 0 && S_ISREG(st.st_mode) &&
             omarchy_icon_sha256_hex((const uint8_t *)canonical, strlen(canonical),
                                     hex, sizeof(hex)) == 64 &&
             fits(snprintf(out, PATH_MAX, "%s/%s-%lld-%ld-%lld-%ld-%llu-%lld-%u.png",
                           dir, (char *)hex, (long long)st.st_mtim.tv_sec, st.st_mtim.tv_nsec,
                           (long long)st.st_ctim.tv_sec, st.st_ctim.tv_nsec,
                           (unsigned long long)st.st_ino, (long long)st.st_size, px));
    free(canonical);
    return ok;
}

// Self-test fixture: keep the modification second fixed across equal-size
// writes and return the actual cache key even on targets without decoders.
int32_t omarchy_icon_verify_key(const uint8_t *file, size_t len, uint32_t nsec,
                                uint8_t *key, size_t cap)
{
    char path[PATH_MAX], exact[PATH_MAX];
    const struct timespec times[2] = {{0, UTIME_OMIT}, {1700000000, nsec}};
    if (!key || !copy_slice(path, file, len) ||
        utimensat(AT_FDCWD, path, times, 0) || !exact_path(exact, ".", path, 112))
        return 0;
    size_t n = strlen(exact);
    if (n > cap) return 0;
    memcpy(key, exact, n);
    return (int32_t)n;
}

static int simple_cache(const char *dir, const uint8_t *ptr, size_t len, int desktop,
                        uint32_t px, uint8_t *out)
{
    char name[PATH_MAX], path[PATH_MAX];
    if (!copy_slice(name, ptr, len) || !safe_name(name))
        return 0;
    if (fits(snprintf(path, sizeof(path), "%s/%s-%u.png", dir, name, px)) &&
        decode_png(path, px, out, NULL))
        return 1;
    if (desktop && ends_with(name, ".desktop"))
        name[len - 8] = 0;
    else if (ends_with(name, ".png") || ends_with(name, ".svg"))
        name[len - 4] = 0;
    else
        return 0;
    return *name && fits(snprintf(path, sizeof(path), "%s/%s-%u.png", dir, name, px)) &&
           decode_png(path, px, out, NULL);
}

static int ensure_cache_dir(const char *dir)
{
    char path[PATH_MAX];
    strcpy(path, dir);
    for (char *p = path + 1; ; ++p) {
        if (*p && *p != '/')
            continue;
        char saved = *p;
        *p = 0;
        if (mkdir(path, 0700) && errno != EEXIST)
            return 0;
        if (!saved)
            break;
        *p = saved;
    }
    struct stat st;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & 0222);
}

static int write_cache(const char *dir, const char *dest, uint32_t px, const uint8_t *rgba)
{
    static atomic_uint sequence;
    pthread_once(&png_once, init_png);
    if (!png.write || !png.release || !ensure_cache_dir(dir))
        return 0;

    char tmp[PATH_MAX];
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        unsigned seq = atomic_fetch_add_explicit(&sequence, 1, memory_order_relaxed);
        if (!fits(snprintf(tmp, sizeof(tmp), "%s/.icon.%ld.%u.tmp.png",
                           dir, (long)getpid(), seq)))
            return 0;
        int fd = open(tmp, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errno == EEXIST)
                continue;
            return 0;
        }
        PngImage img = {
            .version = PNG_IMAGE_VERSION, .width = px, .height = px, .format = PNG_FORMAT_RGBA
        };
        int ok = close(fd) == 0 && png.write(&img, tmp, 0, rgba, 0, NULL);
        png.release(&img);
        if (ok && rename(tmp, dest) == 0)
            return 1;
        unlink(tmp);
        return 0;
    }
    return 0;
}

int32_t omarchy_icon_load_rgba(
    const uint8_t *icon_name, size_t icon_name_len,
    const uint8_t *desktop_id, size_t desktop_id_len,
    uint32_t desired_px,
    const uint8_t *theme_icon_dir, size_t theme_icon_dir_len,
    const uint8_t *cache_dir, size_t cache_dir_len,
    uint8_t *out_rgba, size_t out_rgba_len,
    OmarchyIconInfo *out_info)
{
    if (out_info)
        *out_info = (OmarchyIconInfo){0};
    if ((!cache_dir && cache_dir_len) || !valid_output(desired_px, out_rgba, out_rgba_len))
        return -EINVAL;

    char source[PATH_MAX], dir[PATH_MAX], exact[PATH_MAX];
    int32_t n = omarchy_icon_resolve_path(icon_name, icon_name_len, desktop_id, desktop_id_len,
                                          theme_icon_dir, theme_icon_dir_len,
                                          (uint8_t *)source, sizeof(source));
    if (n < 0)
        return -EINVAL;

    int cache = cache_dir_len
        ? copy_slice(dir, cache_dir, cache_dir_len)
        : xdg_path(dir, "XDG_CACHE_HOME", ".cache", "omarchy/icon-raster");
    int keyed = cache && n && exact_path(exact, dir, source, desired_px);
    OmarchyIconInfo info = {.width = desired_px, .height = desired_px};
    if (keyed && decode_png(exact, desired_px, out_rgba, NULL)) {
        info.source_kind = OMARCHY_ICON_SRC_CACHE_EXACT;
        info.cache_hit = 1;
    } else {
        int resized = 0;
        int is_svg = n && ends_with(source, ".svg");
        if (n && (is_svg ? rasterize_svg(source, desired_px, out_rgba)
                         : decode_png(source, desired_px, out_rgba, &resized))) {
            info.source_kind = is_svg ? OMARCHY_ICON_SRC_SVG : OMARCHY_ICON_SRC_PNG;
            // A theme symlink may have changed while decoding.
            char after[PATH_MAX];
            if (keyed && (is_svg || resized) && exact_path(after, dir, source, desired_px) &&
                !strcmp(exact, after))
                info.cache_written = write_cache(dir, exact, desired_px, out_rgba);
        } else if (cache && (simple_cache(dir, icon_name, icon_name_len, 0, desired_px, out_rgba) ||
                             simple_cache(dir, desktop_id, desktop_id_len, 1, desired_px, out_rgba))) {
            info.source_kind = OMARCHY_ICON_SRC_CACHE_SIMPLE;
            info.cache_hit = 1;
        } else {
            return 0;
        }
    }
    if (out_info)
        *out_info = info;
    return 1;
}

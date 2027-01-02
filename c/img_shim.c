// CPU-only wallpaper frames. No graphics context or GPU allocation.
#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef uint8_t byte;
typedef uint32_t u32;
extern int32_t omarchy_os_memfd_create(const byte *, size_t);
extern int32_t omarchy_icon_sha256_hex(const uint8_t *, size_t, uint8_t *, size_t);

static size_t pixels(u32 w, u32 h)
{
    return w && h && w <= INT32_MAX / 4u / h ? w * h * 4 : 0;
}

static int map_frame(size_t size, byte **addr)
{
    if (!size) return -1;
    int fd = omarchy_os_memfd_create((const byte *)"wallpaper", 9);
    if (fd < 0) return -1;
    if (!ftruncate(fd, size)) {
        *addr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (*addr != MAP_FAILED) return fd;
    }
    close(fd);
    return -1;
}

int32_t omarchy_img_create_shm_gradient(u32 w, u32 h, u32 top, u32 bottom)
{
    byte *data;
    size_t size = pixels(w, h);
    int fd = map_frame(size, &data);
    if (fd < 0) return -1;
    uint64_t span = h > 1 ? h - 1 : 1;
    for (u32 y = 0; y < h; y++) {
        u32 color = 0xff000000;
        for (int i = 0; i < 24; i += 8) {
            uint64_t a = (top >> i) & 255, b = (bottom >> i) & 255;
            color |= (u32)((a * (span - y) + b * y + span / 2) / span) << i;
        }
        u32 *row = (u32 *)data + y * w;
        for (u32 x = 0; x < w; x++) row[x] = color;
    }
    if (!munmap(data, size)) return fd;
    close(fd);
    return -1;
}

typedef struct { u32 lo, hi; float f; } Sample;
static Sample sample(u32 i, u32 len, u32 target, double step)
{
    double p = (len - target * step) * 0.5 + (i + 0.5) * step - 0.5;
    if (p < 0) p = 0;
    if (p > len - 1) p = len - 1;
    u32 lo = (u32)p;
    return (Sample){ lo, lo + 1 < len ? lo + 1 : lo, (float)(p - lo) };
}

// Source-space coverage of one destination pixel. Only the two boundary
// samples have fractional weight. Calculate coordinates once per column.
typedef struct { u32 lo, hi; float first, last; } Box;
static Box box(u32 i, u32 len, u32 target, double step)
{
    double a = (len - target * step) * 0.5 + i * step;
    double b = a + step;
    if (a < 0) a = 0;
    if (b > len) b = len;
    u32 lo = (u32)a, hi = (u32)ceil(b) - 1;
    return (Box){lo, hi, (float)(lo+1-a), (float)(b-hi)};
}

static int cover_area(const byte *src, u32 sw, u32 sh, byte *dst, u32 dw, u32 dh,
                      double step, int blue)
{
    Box *cols = calloc(dw, sizeof(Box));
    if (!cols) return -1;
    for (u32 x = 0; x < dw; x++) cols[x] = box(x, sw, dw, step);
    float norm = (float)(1.0 / (step * step));
    for (u32 y = 0; y < dh; y++) {
        Box r = box(y, sh, dh, step);
        for (u32 x = 0; x < dw; x++, dst += 4) {
            Box c = cols[x];
            float sums[3] = {0};
            for (u32 j = r.lo; j <= r.hi; j++) {
                const byte *p = src + 4*(j*sw+c.lo);
                float vy = j == r.lo ? r.first : j == r.hi ? r.last : 1;
                for (u32 k = c.lo; k <= c.hi; k++, p += 4) {
                    float area = vy * (k == c.lo ? c.first : k == c.hi ? c.last : 1);
                    for (int q = 0; q < 3; q++) sums[q] += p[q]*area;
                }
            }
            dst[0] = (byte)(sums[blue]*norm+0.5f);
            dst[1] = (byte)(sums[1]*norm+0.5f);
            dst[2] = (byte)(sums[2-blue]*norm+0.5f);
            dst[3] = 255;
        }
    }
    free(cols);
    return 0;
}

static void crop_rows(const byte *src, u32 sw, u32 sh, byte *dst, u32 dw, u32 dh)
{
    src += 4 * ((sh-dh)/2 * sw + (sw-dw)/2);
    for (u32 y = 0; y < dh; y++) memcpy(dst + 4*y*dw, src + 4*y*sw, 4*dw);
}

static int cover(const byte *src, size_t sn, u32 sw, u32 sh,
                 byte *dst, size_t dn, u32 dw, u32 dh, int blue)
{
    if (!src || !dst || !pixels(sw, sh) || pixels(sw, sh) > sn ||
        !pixels(dw, dh) || pixels(dw, dh) > dn) return -1;
    if (sw >= dw && sh >= dh && (sw == dw || sh == dh)) {
        if (!blue) { crop_rows(src, sw, sh, dst, dw, dh); return 0; }
        src += 4 * ((sh - dh) / 2 * sw + (sw - dw) / 2);
        for (u32 y = 0; y < dh; y++)
            for (u32 x = 0; x < dw; x++, dst += 4) {
                const byte *s = src + 4 * (y * sw + x);
                dst[0] = s[2]; dst[1] = s[1]; dst[2] = s[0]; dst[3] = 255;
            }
        return 0;
    }
    double sx = (double)sw / dw, sy = (double)sh / dh, step = sx < sy ? sx : sy;
    if (step > 1.5) return cover_area(src, sw, sh, dst, dw, dh, step, blue);
    Sample *cols = calloc(dw, sizeof(Sample));
    if (!cols) return -1;
    for (u32 x = 0; x < dw; x++) cols[x] = sample(x, sw, dw, step);
    for (u32 y = 0; y < dh; y++) {
        Sample row = sample(y, sh, dh, step);
        const byte *a = src + 4 * sw * row.lo, *b = src + 4 * sw * row.hi;
        for (u32 x = 0; x < dw; x++, dst += 4) {
            Sample c = cols[x];
            for (int i = 0; i < 3; i++) {
                float top = a[c.lo*4+i] * (1-c.f) + a[c.hi*4+i] * c.f;
                float bot = b[c.lo*4+i] * (1-c.f) + b[c.hi*4+i] * c.f;
                dst[blue ? 2-i : i] = (byte)(top * (1-row.f) + bot * row.f + 0.5f);
            }
            dst[3] = 255;
        }
    }
    free(cols);
    return 0;
}

int32_t omarchy_img_blit_cover_xrgb(const byte *src, size_t sn, u32 sw, u32 sh,
                                    byte *dst, size_t dn, u32 dw, u32 dh)
{
    return cover(src, sn, sw, sh, dst, dn, dw, dh, 2);
}

static const byte *read_frame(int fd, size_t size)
{
    struct stat st;
    if (!size || fd < 0 || fstat(fd, &st) || st.st_size < (off_t)size) return NULL;
    void *p = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
    return p == MAP_FAILED ? NULL : p;
}

int32_t omarchy_img_crop_xrgb_shm(int src_fd, u32 sw, u32 sh, u32 dw, u32 dh)
{
    if (dw > sw || dh > sh || !pixels(dw, dh)) return -1;
    const byte *src = read_frame(src_fd, pixels(sw, sh));
    if (!src) return -1;
    byte *dst;
    int fd = map_frame(pixels(dw,dh), &dst);
    if (fd >= 0) {
        crop_rows(src, sw, sh, dst, dw, dh);
        munmap(dst, pixels(dw,dh));
    }
    munmap((void *)src, pixels(sw,sh));
    return fd;
}

static u32 be32(const byte *p)
{
    return (u32)p[0]<<24 | (u32)p[1]<<16 | (u32)p[2]<<8 | p[3];
}
static void put32(byte *p, u32 v)
{
    p[0] = v>>24; p[1] = v>>16; p[2] = v>>8; p[3] = v;
}
static u32 crc(const byte *p, size_t n)
{
    u32 c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((0u - (c & 1)) & 0xedb88320);
    }
    return ~c;
}
static u32 adler(const byte *p, size_t n)
{
    u32 a = 1, b = 0;
    while (n) {
        size_t k = n > 5552 ? 5552 : n;
        n -= k;
        while (k--) { a += *p++; b += a; }
        a %= 65521; b %= 65521;
    }
    return b << 16 | a;
}

// RFC 1951. Read low bits first, then walk canonical codes in length order.
typedef struct { const byte *p, *end; u32 word; int count, bad; } Bits;
typedef struct { int count[16], symbol[288]; } Tree;
static u32 take(Bits *b, int n)
{
    while (b->count < n) {
        if (b->p == b->end) { b->bad = 1; return 0; }
        b->word |= (u32)*b->p++ << b->count;
        b->count += 8;
    }
    u32 v = b->word & ((1u << n) - 1);
    b->word >>= n; b->count -= n;
    return v;
}
static int build(Tree *t, const byte *lengths, int n)
{
    memset(t->count, 0, sizeof(t->count));
    for (int i = 0; i < n; i++) t->count[lengths[i]]++;
    int left = 1, offset[16] = {0};
    for (int i = 1; i <= 15; i++) {
        left = left * 2 - t->count[i];
        if (left < 0) return 0;
        if (i > 1) offset[i] = offset[i-1] + t->count[i-1];
    }
    for (int i = 0; i < n; i++) if (lengths[i]) t->symbol[offset[lengths[i]]++] = i;
    return 1;
}
static int symbol(Bits *b, const Tree *t)
{
    int code = 0, index = 0;
    for (int i = 1; i <= 15; i++) {
        code = code * 2 + take(b, 1);
        if (code < t->count[i]) return t->symbol[index + code];
        code -= t->count[i]; index += t->count[i];
    }
    return -1;
}
static int trees(Bits *b, int type, Tree *lit, Tree *dist)
{
    byte lens[320];
    int nl = 288, nd = 32;
    if (type == 1) {
        for (int i = 0; i < nl; i++) lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        memset(lens + nl, 5, nd);
    } else {
        static const byte order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        nl = 257 + take(b, 5); nd = 1 + take(b, 5);
        int nc = 4 + take(b, 4);
        byte codes[19] = {0};
        for (int i = 0; i < nc; i++) codes[order[i]] = take(b, 3);
        if (nl > 286 || !build(lit, codes, 19)) return 0;
        for (int i = 0; i < nl + nd;) {
            int s = symbol(b, lit);
            if (s < 0 || b->bad || (s == 16 && !i)) return 0;
            if (s < 16) { lens[i++] = s; continue; }
            int repeat = s == 18 ? 11 + take(b, 7) : 3 + take(b, s == 16 ? 2 : 3);
            if (repeat > nl + nd - i) return 0;
            memset(lens + i, s == 16 ? lens[i-1] : 0, repeat);
            i += repeat;
        }
    }
    return lens[256] && build(lit, lens, nl) && build(dist, lens + nl, nd);
}
static int inflate_png(const byte *src, size_t n, byte *out, size_t cap)
{
    if (n < 6 || (src[0] & 15) != 8 || src[0] > 0x78 || (src[1] & 32) ||
        (256 * src[0] + src[1]) % 31) return 0;
    Bits b = { .p = src + 2, .end = src + n - 4 };
    size_t pos = 0;
    int final;
    do {
        final = take(&b, 1);
        int type = take(&b, 2);
        if (b.bad || type == 3) return 0;
        if (!type) {
            b.count = 0; b.word = 0;
            u32 len = take(&b, 16);
            if ((len ^ take(&b, 16)) != 65535 || b.bad || len > cap-pos ||
                len > (size_t)(b.end-b.p)) return 0;
            memcpy(out + pos, b.p, len);
            pos += len; b.p += len;
            continue;
        }
        Tree lit, dist;
        if (!trees(&b, type, &lit, &dist)) return 0;
        for (;;) {
            int s = symbol(&b, &lit);
            if (b.bad || s < 0 || s > 285) return 0;
            if (s == 256) break;
            if (pos == cap) return 0;
            if (s < 256) { out[pos++] = s; continue; }
            static const uint16_t base[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,
                                            31,35,43,51,59,67,83,99,115,131,163,195,227,258};
            int k = s - 257;
            u32 len = base[k] + take(&b, k < 8 || k == 28 ? 0 : k/4 - 1);
            int d = symbol(&b, &dist);
            if (d < 0 || d > 29) return 0;
            int extra = d < 4 ? 0 : d/2 - 1;
            u32 back = d < 4 ? (u32)d + 1 : 1 + ((2u + (d & 1)) << extra) + take(&b, extra);
            if (b.bad || back > pos || len > cap - pos) return 0;
            while (len--) { out[pos] = out[pos-back]; pos++; }
        }
    } while (!final);
    return pos == cap && b.p == b.end && adler(out, pos) == be32(b.end);
}

static const byte signature[] = {137,80,78,71,13,10,26,10};
static int paeth(int a, int b, int c)
{
    int x = abs(b-c), y = abs(a-c), z = abs(a+b-2*c);
    return x <= y && x <= z ? a : y <= z ? b : c;
}

// A decoded image is always owned by the caller, except WebP's native buffer.
typedef struct { byte *rgba; u32 w, h; int bgra; } Image;
static int alloc_image(Image *im, u32 w, u32 h)
{
    size_t n = pixels(w, h);
    if (!n || n > 256u * 1024 * 1024) return 0;
    *im = (Image){ malloc(n), w, h, 0 };
    return im->rgba != NULL;
}

static int builtin_png(Image *im, const byte *p, size_t n)
{
    if (n < 45 || be32(p+8) != 13 || memcmp(p+12, "IHDR", 4) ||
        p[24] != 8 || p[25] > 6 || p[26] || p[27] || p[28] > 1) return 0;
    u32 w = be32(p+16), h = be32(p+20);
    int type = p[25], channels = (int[]){1,0,3,1,2,0,4}[type];
    if (!channels || !alloc_image(im, w, h)) return 0;
    // Adam7 has seven independently filtered passes. Pass 7 alone is plain PNG.
    static const byte passes[][4] = {
        {0,0,8,8},{4,0,8,8},{0,4,4,8},{2,0,4,4},{0,2,2,4},{1,0,2,2},{0,1,1,2},{0,0,1,1}
    };
    int first = p[28] ? 0 : 7, stop = p[28] ? 7 : 8;
    size_t stride[8] = {0}, size = 0, used = 0, colors = 0;
    for (int i = first; i < stop; i++) {
        const byte *pass = passes[i];
        if (w <= pass[0] || h <= pass[1]) continue;
        stride[i] = 1 + ((w-pass[0]+pass[2]-1)/pass[2]) * channels;
        size += stride[i] * ((h-pass[1]+pass[3]-1)/pass[3]);
    }
    byte *raw = malloc(size), *packed = malloc(n);
    const byte *palette = NULL;
    int ok = 0, ended = 0;
    if (!raw || !packed) goto done;
    for (size_t off = 8; n - off >= 12;) {
        size_t len = be32(p + off);
        const byte *tag = p + off + 4, *data = tag + 4;
        if (len > n-off-12 || crc(tag, len+4) != be32(data+len)) goto done;
        if (!memcmp(tag, "IDAT", 4)) {
            memcpy(packed + used, data, len);
            used += len;
        } else if (!memcmp(tag, "PLTE", 4)) {
            if (len > 768 || len % 3) goto done;
            palette = data; colors = len/3;
        } else if (!memcmp(tag, "IEND", 4)) { ended = !len; break; }
        off += len + 12;
    }
    if (!ended || !inflate_png(packed, used, raw, size)) goto done;
    byte *next = raw;
    for (int pass_id = first; pass_id < stop; pass_id++) {
        const byte *pass = passes[pass_id];
        size_t pitch = stride[pass_id];
        if (!pitch) continue;
        for (u32 y = pass[1]; y < h; y += pass[3]) {
            byte *row = next + 1;
            next += pitch;
            int filter = row[-1];
            if (filter > 4) goto done;
            for (size_t i = 0; filter && i < pitch - 1; i++) {
                int a = i >= (size_t)channels ? row[i-channels] : 0;
                int b = y > pass[1] ? (row-pitch)[i] : 0;
                int c = y > pass[1] && i >= (size_t)channels ? (row-pitch)[i-channels] : 0;
                row[i] += filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a+b)/2 : paeth(a,b,c);
            }
            for (u32 x = pass[0]; x < w; x += pass[2], row += channels) {
                byte *out = im->rgba + 4 * (y*w+x);
                if (type == 3) {
                    if (*row >= colors) goto done;
                    memcpy(out, palette + *row * 3, 3);
                } else if (channels < 3) memset(out, *row, 3);
                else memcpy(out, row, 3);
                out[3] = type == 4 || type == 6 ? row[channels-1] : 255;
            }
        }
    }
    ok = 1;
done:
    free(raw); free(packed);
    if (!ok) { free(im->rgba); im->rgba = NULL; }
    return ok;
}

/* Static lazy dlopen handles (loaded once per process, never dlclosed) */

typedef struct {
    void *lib;
    int (*begin)(void *, const void *, size_t);
    int (*finish)(void *, const void *, void *, int, void *);
    void (*release)(void *);
} PngLib;

static PngLib g_png;
static pthread_once_t g_png_once = PTHREAD_ONCE_INIT;
static void png_lib_init(void)
{
    g_png.lib = dlopen("libpng16.so.16", RTLD_LAZY | RTLD_LOCAL);
    if (!g_png.lib) return;
    g_png.begin = dlsym(g_png.lib, "png_image_begin_read_from_memory");
    g_png.finish = dlsym(g_png.lib, "png_image_finish_read");
    g_png.release = dlsym(g_png.lib, "png_image_free");
}

static int png_decode(Image *im, const byte *p, size_t n)
{
    pthread_once(&g_png_once, png_lib_init);
    if (g_png.begin && g_png.finish && g_png.release) {
        struct {
            void *opaque;
            u32 version, w, h, format, flags, colors, error;
            char message[64];
        } png = { .version = 1 };
        int ok = 0;
        if (g_png.begin(&png, p, n)) {
            png.format = 3; // PNG_FORMAT_RGBA
            if (alloc_image(im, png.w, png.h)) ok = g_png.finish(&png, NULL, im->rgba, 0, NULL);
            g_png.release(&png);
        }
        if (ok) return 1;
        free(im->rgba); im->rgba = NULL;
    }
    return builtin_png(im, p, n);
}

// A single IDAT stream with stored blocks, including rows wider than 65535.
int32_t omarchy_img_encode_png_rgba(const byte *src, size_t len, u32 w, u32 h, byte *out, size_t cap)
{
    size_t bytes = pixels(w, h);
    if (!src || !out || !bytes || len < bytes) return -1;
    size_t n = bytes + h, z = 6 + n + 5 * ((n + 65534) / 65535);
    if (z > INT32_MAX - 57 || cap < 57 + z) return -1;
    byte *raw = malloc(n);
    if (!raw) return -1;
    for (u32 y = 0; y < h; y++) {
        byte *row = raw + y * (4*w + 1);
        *row = 0;
        memcpy(row+1, src + 4*w*y, 4*w);
    }
    memcpy(out, signature, 8); put32(out+8, 13); memcpy(out+12, "IHDR", 4);
    put32(out+16, w); put32(out+20, h); memcpy(out+24, "\x08\x06\0\0\0", 5);
    put32(out+29, crc(out+12, 17)); put32(out+33, z); memcpy(out+37, "IDAT\x78\x01", 6);
    byte *p = out+43;
    for (size_t pos = 0; pos < n;) {
        u32 k = n-pos > 65535 ? 65535 : n-pos;
        *p++ = pos+k == n; *p++ = k; *p++ = k>>8; *p++ = ~k; *p++ = (~k)>>8;
        memcpy(p, raw+pos, k); p += k; pos += k;
    }
    put32(p, adler(raw, n)); free(raw);
    put32(p+4, crc(out+37, z+4)); put32(p+8, 0);
    memcpy(p+12, "IEND", 4); put32(p+16, crc(p+12, 4));
    return (int)(57+z);
}

// Both libjpeg ABIs share this prefix. Only the library touches the private
// tail. jpeg_CreateDecompress validates the version and exact public size.
typedef struct {
    void *err, *mem, *progress;
    jmp_buf *jump;
    int decompress, state;
    void *src;
    u32 w, h;
    int components, color, output;
    uint64_t tail[96];
} Jpeg;
static void jpeg_error(Jpeg *j) { longjmp(*j->jump, 1); }

typedef struct {
    void *err, *mem, *progress;
    jmp_buf *jump;
    int decompress, state;
    void *dest;
    u32 w, h;
    int components, color;
    uint64_t tail[96];
} JpegComp;
static void jpeg_comp_error(JpegComp *j) { longjmp(*j->jump, 1); }

typedef struct { int num, denom; } TjScalingFactor;
enum { TJPF_RGBA = 7, TJPF_BGRA = 8, TJSAMP_420 = 2, TJFLAG_FASTDCT = 2048 };

typedef struct {
    void *lib;
    void *(*init_dec)(void);
    int (*header3)(void *, const byte *, unsigned long, int *, int *, int *, int *);
    int (*decomp2)(void *, const byte *, unsigned long, byte *, int, int, int, int, int);
    TjScalingFactor *(*scaling_factors)(int *);
    int (*destroy)(void *);
    void *(*init_comp)(void);
    int (*comp2)(void *, const byte *, int, int, int, int, byte **, unsigned long *, int, int, int);
    void (*tj_free)(byte *);
} TurboLib;

static TurboLib g_tj;
static pthread_once_t g_tj_once = PTHREAD_ONCE_INIT;
static void tj_lib_init(void)
{
    g_tj.lib = dlopen("libturbojpeg.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!g_tj.lib) return;
    g_tj.init_dec = dlsym(g_tj.lib, "tjInitDecompress");
    g_tj.header3 = dlsym(g_tj.lib, "tjDecompressHeader3");
    g_tj.decomp2 = dlsym(g_tj.lib, "tjDecompress2");
    g_tj.scaling_factors = dlsym(g_tj.lib, "tjGetScalingFactors");
    g_tj.destroy = dlsym(g_tj.lib, "tjDestroy");
    g_tj.init_comp = dlsym(g_tj.lib, "tjInitCompress");
    g_tj.comp2 = dlsym(g_tj.lib, "tjCompress2");
    g_tj.tj_free = dlsym(g_tj.lib, "tjFree");
}

typedef struct {
    void *lib;
    int version;
    int try_both;
    void *(*errors)(void *);
    void (*create_dec)(Jpeg *, int, size_t);
    void (*mem_src)(Jpeg *, const byte *, unsigned long);
    int (*read_header)(Jpeg *, int);
    int (*start_dec)(Jpeg *);
    u32 (*read_scanlines)(Jpeg *, byte **, u32);
    void (*destroy_dec)(Jpeg *);
    void (*create_comp)(JpegComp *, int, size_t);
    void (*mem_dest)(JpegComp *, byte **, unsigned long *);
    void (*set_defaults)(JpegComp *);
    void (*set_quality)(JpegComp *, int, int);
    void (*start_comp)(JpegComp *, int);
    u32 (*write_scanlines)(JpegComp *, byte **, u32);
    void (*finish_comp)(JpegComp *);
    void (*destroy_comp)(JpegComp *);
} JpegLib;

static JpegLib g_jpeg;
static pthread_once_t g_jpeg_once = PTHREAD_ONCE_INIT;
static void jpeg_lib_init(void)
{
    const char *names[] = { "libjpeg.so.8", "libjpeg.so.62", "libjpeg.so" };
    for (int i = 0; i < 3 && !g_jpeg.lib; i++) {
        g_jpeg.lib = dlopen(names[i], RTLD_LAZY | RTLD_LOCAL);
        if (g_jpeg.lib) {
            g_jpeg.version = i ? 62 : 80;
            g_jpeg.try_both = (i == 2);
        }
    }
    if (!g_jpeg.lib) return;
    g_jpeg.errors = dlsym(g_jpeg.lib, "jpeg_std_error");
    g_jpeg.create_dec = dlsym(g_jpeg.lib, "jpeg_CreateDecompress");
    g_jpeg.mem_src = dlsym(g_jpeg.lib, "jpeg_mem_src");
    g_jpeg.read_header = dlsym(g_jpeg.lib, "jpeg_read_header");
    g_jpeg.start_dec = dlsym(g_jpeg.lib, "jpeg_start_decompress");
    g_jpeg.read_scanlines = dlsym(g_jpeg.lib, "jpeg_read_scanlines");
    g_jpeg.destroy_dec = dlsym(g_jpeg.lib, "jpeg_destroy_decompress");
    g_jpeg.create_comp = dlsym(g_jpeg.lib, "jpeg_CreateCompress");
    g_jpeg.mem_dest = dlsym(g_jpeg.lib, "jpeg_mem_dest");
    g_jpeg.set_defaults = dlsym(g_jpeg.lib, "jpeg_set_defaults");
    g_jpeg.set_quality = dlsym(g_jpeg.lib, "jpeg_set_quality");
    g_jpeg.start_comp = dlsym(g_jpeg.lib, "jpeg_start_compress");
    g_jpeg.write_scanlines = dlsym(g_jpeg.lib, "jpeg_write_scanlines");
    g_jpeg.finish_comp = dlsym(g_jpeg.lib, "jpeg_finish_compress");
    g_jpeg.destroy_comp = dlsym(g_jpeg.lib, "jpeg_destroy_compress");
}

/* libwebp ABI v0x0209 structs (matches <webp/decode.h> on x86_64 & ARMv7) */
#define OMARCHY_WEBP_ABI 0x0209
typedef struct {
    int width, height, has_alpha, has_animation, format;
    uint32_t pad[5];
} WebpFeatures;
typedef struct { byte *rgba; int stride; size_t size; } WebpRgbaBuf;
typedef struct {
    byte *y, *u, *v, *a;
    int y_stride, u_stride, v_stride, a_stride;
    size_t y_size, u_size, v_size, a_size;
} WebpYuvaBuf;
typedef struct {
    int colorspace;
    int width, height, is_external_memory;
    union { WebpRgbaBuf RGBA; WebpYuvaBuf YUVA; } u;
    uint32_t pad[4];
    byte *private_memory;
} WebpDecBuf;
typedef struct {
    int bypass_filtering, no_fancy_upsampling;
    int use_cropping, crop_left, crop_top, crop_width, crop_height;
    int use_scaling, scaled_width, scaled_height;
    int use_threads, dithering_strength, flip, alpha_dithering_strength;
    uint32_t pad[5];
} WebpDecOpts;
typedef struct {
    WebpFeatures input;
    WebpDecBuf output;
    WebpDecOpts options;
} WebpDecCfg;

typedef struct {
    void *lib;
    int (*get_info)(const byte *, size_t, int *, int *);
    byte *(*decode_rgba)(const byte *, size_t, int *, int *);
    void (*webp_free)(void *);
    int (*init_cfg)(WebpDecCfg *, int);
    int (*decode_cfg)(const byte *, size_t, WebpDecCfg *);
    void (*free_dec_buf)(WebpDecBuf *);
} WebpLib;

static WebpLib g_webp;
static pthread_once_t g_webp_once = PTHREAD_ONCE_INIT;
static void webp_lib_init(void)
{
    const char *names[] = { "libwebp.so.7", "libwebp.so.6", "libwebp.so" };
    for (int i = 0; i < 3 && !g_webp.lib; i++)
        g_webp.lib = dlopen(names[i], RTLD_LAZY | RTLD_LOCAL);
    if (!g_webp.lib) return;
    g_webp.get_info = dlsym(g_webp.lib, "WebPGetInfo");
    g_webp.decode_rgba = dlsym(g_webp.lib, "WebPDecodeRGBA");
    g_webp.webp_free = dlsym(g_webp.lib, "WebPFree");
    g_webp.init_cfg = dlsym(g_webp.lib, "WebPInitDecoderConfigInternal");
    g_webp.decode_cfg = dlsym(g_webp.lib, "WebPDecode");
    g_webp.free_dec_buf = dlsym(g_webp.lib, "WebPFreeDecBuffer");
}

static void cover_dims(u32 sw, u32 sh, u32 tw, u32 th, u32 *cw, u32 *ch)
{
    if (!sw || !sh || !tw || !th) { *cw = sw; *ch = sh; return; }
    uint64_t a = (uint64_t)sw * th, b = (uint64_t)sh * tw;
    u32 rw, rh;
    if (a > b) {
        rh = th;
        rw = (u32)((a + sh - 1) / sh);
    } else {
        rw = tw;
        rh = (u32)((b + sw - 1) / sw);
    }
    if (rw < tw) rw = tw;
    if (rh < th) rh = th;
    if (rw > sw) rw = sw;
    if (rh > sh) rh = sh;
    *cw = rw;
    *ch = rh;
}

static int jpeg_read(int version, Image *im, const byte *data, size_t n, Jpeg *j)
{
    if (!g_jpeg.errors || !g_jpeg.create_dec || !g_jpeg.mem_src || !g_jpeg.read_header ||
        !g_jpeg.start_dec || !g_jpeg.read_scanlines || !g_jpeg.destroy_dec) return 0;
    struct { void (*fatal)(Jpeg *); uint64_t rest[40]; } err;
    jmp_buf jump;
    j->err = g_jpeg.errors(&err); err.fatal = jpeg_error; j->jump = &jump;
    if (setjmp(jump)) {
        if (j->mem) g_jpeg.destroy_dec(j);
        free(im->rgba); im->rgba = NULL;
        return 0;
    }
    size_t size = sizeof(void *) == 4 ? (version == 80 ? 488 : 464) : (version == 80 ? 656 : 632);
    g_jpeg.create_dec(j, version, size);
    g_jpeg.mem_src(j, data, n);
    if (g_jpeg.read_header(j, 1) != 1 || !alloc_image(im, j->w, j->h)) jpeg_error(j);
    j->output = 2; // JCS_RGB
    if (!g_jpeg.start_dec(j)) jpeg_error(j);
    for (u32 y = 0; y < im->h; y++) {
        byte *row = im->rgba + y * im->w * 4;
        if (g_jpeg.read_scanlines(j, &row, 1) != 1) jpeg_error(j);
        for (u32 x = im->w; x--;) {
            memmove(row + x*4, row + x*3, 3);
            row[x*4+3] = 255;
        }
    }
    g_jpeg.destroy_dec(j);
    return 1;
}

static int turbo_decode_ex(Image *im, const byte *data, size_t n, u32 tw, u32 th,
                           int want_rgba, byte *direct_out)
{
    pthread_once(&g_tj_once, tj_lib_init);
    if (!g_tj.init_dec || !g_tj.header3 || !g_tj.decomp2 || !g_tj.destroy) return 0;
    void *ctx = g_tj.init_dec();
    if (!ctx) return 0;
    int w = 0, h = 0, sampling = 0, space = 0, ok = 0;
    if (!g_tj.header3(ctx, data, n, &w, &h, &sampling, &space) && w > 0 && h > 0) {
        int dw = w, dh = h, flags = 0;
        if (tw > 0 && th > 0 && ((u32)w > tw || (u32)h > th) && g_tj.scaling_factors) {
            u32 cw = tw, ch = th;
            cover_dims((u32)w, (u32)h, tw, th, &cw, &ch);
            int nf = 0;
            TjScalingFactor *factors = g_tj.scaling_factors(&nf);
            if (factors && nf > 0) {
                for (int i = 0; i < nf; i++) {
                    int num = factors[i].num, den = factors[i].denom;
                    if (num <= 0 || den <= 0 || num > den) continue;
                    int sw = (w * num + den - 1) / den;
                    int sh = (h * num + den - 1) / den;
                    if ((u32)sw >= cw && (u32)sh >= ch &&
                        (uint64_t)sw * (uint64_t)sh < (uint64_t)dw * (uint64_t)dh) {
                        dw = sw; dh = sh;
                    }
                }
            }
            /* Thumbnails (RGBA) use the accurate IDCT for crisp Retina previews;
             * full-screen wallpaper decodes keep the fast path. */
            flags = want_rgba ? 0 : TJFLAG_FASTDCT;
        }
        int pf = want_rgba ? TJPF_RGBA : TJPF_BGRA;
        if (direct_out && (u32)dw == tw && (u32)dh == th) {
            ok = !g_tj.decomp2(ctx, data, n, direct_out, dw, 0, dh, pf, flags);
            if (ok) { im->rgba = NULL; im->w = (u32)dw; im->h = (u32)dh; im->bgra = want_rgba ? 0 : 1; }
        } else if (alloc_image(im, (u32)dw, (u32)dh)) {
            ok = !g_tj.decomp2(ctx, data, n, im->rgba, dw, 0, dh, pf, flags);
            if (ok) im->bgra = want_rgba ? 0 : 1;
            else { free(im->rgba); im->rgba = NULL; }
        }
    }
    g_tj.destroy(ctx);
    return ok;
}

static int jpeg_decode_ex(Image *im, const byte *data, size_t n, u32 tw, u32 th,
                          int want_rgba, byte *direct_out)
{
    if (turbo_decode_ex(im, data, n, tw, th, want_rgba, direct_out)) return 1;
    pthread_once(&g_jpeg_once, jpeg_lib_init);
    if (!g_jpeg.lib) return 0;
    Jpeg j = {0};
    int ok = jpeg_read(g_jpeg.version, im, data, n, &j);
    if (!ok && g_jpeg.try_both) {
        memset(&j, 0, sizeof(j));
        ok = jpeg_read(80, im, data, n, &j);
    }
    if (ok && want_rgba && direct_out && im->rgba && im->w == tw && im->h == th && !im->bgra) {
        memcpy(direct_out, im->rgba, pixels(tw, th));
        free(im->rgba);
        im->rgba = NULL;
    }
    return ok;
}

static int webp_decode_ex(Image *im, const byte *data, size_t n, u32 tw, u32 th,
                          int fast_thumb, void (**out_release)(void *))
{
    pthread_once(&g_webp_once, webp_lib_init);
    if (!g_webp.lib || !g_webp.get_info) return 0;
    int sw = 0, sh = 0;
    if (!g_webp.get_info(data, n, &sw, &sh) || sw <= 0 || sh <= 0) return 0;
    if (tw > 0 && th > 0 && ((u32)sw > tw || (u32)sh > th) &&
        g_webp.init_cfg && g_webp.decode_cfg && g_webp.free_dec_buf) {
        u32 cw = tw, ch = th;
        cover_dims((u32)sw, (u32)sh, tw, th, &cw, &ch);
        if (cw <= 4096 && ch <= 4096 && alloc_image(im, cw, ch)) {
            WebpDecCfg cfg;
            memset(&cfg, 0, sizeof(cfg));
            if (g_webp.init_cfg(&cfg, OMARCHY_WEBP_ABI)) {
                cfg.output.colorspace = 1; // MODE_RGBA
                cfg.output.is_external_memory = 1;
                cfg.output.u.RGBA.rgba = im->rgba;
                cfg.output.u.RGBA.stride = (int)(cw * 4);
                cfg.output.u.RGBA.size = pixels(cw, ch);
                cfg.options.use_scaling = 1;
                cfg.options.scaled_width = (int)cw;
                cfg.options.scaled_height = (int)ch;
                /* Retina thumbnails: keep the in-loop deblocking filter and fancy
                 * chroma upsampling on so downscaled previews never look blocky. */
                (void)fast_thumb;
                cfg.options.bypass_filtering = 0;
                cfg.options.no_fancy_upsampling = 0;
                cfg.options.use_threads = 1;
                int st = g_webp.decode_cfg(data, n, &cfg);
                g_webp.free_dec_buf(&cfg.output);
                if (st == 0) {
                    *out_release = free;
                    return 1;
                }
            }
            free(im->rgba);
            im->rgba = NULL;
        }
    }
    if (g_webp.decode_rgba && g_webp.webp_free &&
        pixels((u32)sw, (u32)sh) && pixels((u32)sw, (u32)sh) <= 256u*1024*1024) {
        im->rgba = g_webp.decode_rgba(data, n, &sw, &sh);
        if (im->rgba) {
            im->w = (u32)sw; im->h = (u32)sh;
            *out_release = g_webp.webp_free;
            return 1;
        }
    }
    return 0;
}

static int jpeg_encode_rgba_q85(const byte *rgba, u32 w, u32 h, byte **out_buf,
                                unsigned long *out_len, int *used_tj)
{
    *out_buf = NULL; *out_len = 0; *used_tj = 0;
    pthread_once(&g_tj_once, tj_lib_init);
    if (g_tj.init_comp && g_tj.comp2 && g_tj.destroy && g_tj.tj_free) {
        void *ctx = g_tj.init_comp();
        if (ctx) {
            byte *buf = NULL;
            unsigned long sz = 0;
            int rc = g_tj.comp2(ctx, rgba, (int)w, (int)(w * 4), (int)h,
                                TJPF_RGBA, &buf, &sz, TJSAMP_420, 85, TJFLAG_FASTDCT);
            g_tj.destroy(ctx);
            if (!rc && buf && sz > 0) {
                *out_buf = buf; *out_len = sz; *used_tj = 1;
                return 1;
            }
            if (buf) g_tj.tj_free(buf);
        }
    }
    pthread_once(&g_jpeg_once, jpeg_lib_init);
    if (!g_jpeg.lib || !g_jpeg.errors || !g_jpeg.create_comp || !g_jpeg.mem_dest ||
        !g_jpeg.set_defaults || !g_jpeg.set_quality || !g_jpeg.start_comp ||
        !g_jpeg.write_scanlines || !g_jpeg.finish_comp || !g_jpeg.destroy_comp) return 0;
    byte *rgb_row = malloc((size_t)w * 3);
    if (!rgb_row) return 0;
    int versions[2] = { g_jpeg.version, g_jpeg.try_both ? 80 : 0 };
    for (int vi = 0; vi < 2; vi++) {
        int ver = versions[vi];
        if (!ver) continue;
        JpegComp j;
        memset(&j, 0, sizeof(j));
        struct { void (*fatal)(JpegComp *); uint64_t rest[40]; } err;
        jmp_buf jump;
        byte *buf = NULL;
        unsigned long sz = 0;
        j.err = g_jpeg.errors(&err); err.fatal = jpeg_comp_error; j.jump = &jump;
        if (setjmp(jump)) {
            if (j.mem) g_jpeg.destroy_comp(&j);
            free(buf);
            continue;
        }
        size_t csz = sizeof(void *) == 4 ? (ver == 80 ? 432 : 376) : (ver == 80 ? 584 : 520);
        g_jpeg.create_comp(&j, ver, csz);
        g_jpeg.mem_dest(&j, &buf, &sz);
        j.w = w; j.h = h; j.components = 3; j.color = 2; // JCS_RGB
        g_jpeg.set_defaults(&j);
        g_jpeg.set_quality(&j, 85, 1);
        g_jpeg.start_comp(&j, 1);
        for (u32 y = 0; y < h; y++) {
            const byte *src_row = rgba + (size_t)y * w * 4;
            for (u32 x = 0; x < w; x++) {
                rgb_row[x*3 + 0] = src_row[x*4 + 0];
                rgb_row[x*3 + 1] = src_row[x*4 + 1];
                rgb_row[x*3 + 2] = src_row[x*4 + 2];
            }
            byte *rp = rgb_row;
            g_jpeg.write_scanlines(&j, &rp, 1);
        }
        g_jpeg.finish_comp(&j);
        g_jpeg.destroy_comp(&j);
        if (buf && sz > 0) {
            free(rgb_row);
            *out_buf = buf; *out_len = sz; *used_tj = 0;
            return 1;
        }
        free(buf);
    }
    free(rgb_row);
    return 0;
}

static u32 le16(const byte *p) { return (u32)p[1] << 8 | p[0]; }
static u32 le32(const byte *p) { return le16(p+2) << 16 | le16(p); }

// Windows BI_RGB. Rows are padded to four bytes, and a negative height
// indicates top-down storage. The spare byte of BGRX is not an alpha channel.
static void bmp_decode(Image *im, const byte *data, size_t n)
{
    if (n < 54 || le32(data+14) < 40 || le16(data+26) != 1 || le32(data+30)) return;
    u32 offset = le32(data+10), w = le32(data+18), height = le32(data+22);
    u32 h = height >> 31 ? 0u - height : height;
    u32 bits = le16(data+28);
    if (offset > n || offset < 54 || le32(data+14) > offset-14 || (bits != 24 && bits != 32) ||
        !pixels(w,h)) return;
    u32 step = bits / 8, stride = (w * step + 3) & ~3u;
    if (h > (n-offset)/stride || !alloc_image(im,w,h)) return;
    byte *dst = im->rgba;
    for (u32 y = 0; y < h; ++y) {
        const byte *row = data + offset + (height == h ? h-1-y : y) * stride;
        for (u32 x = 0; x < w; ++x, row += step, dst += 4) {
            dst[0] = row[2]; dst[1] = row[1]; dst[2] = row[0]; dst[3] = 255;
        }
    }
}

static int gif_frame(Image *im, Bits bits, int depth, const byte *palette, int colors,
                     int transparent, u32 left, u32 top, u32 width, u32 height, int interlaced)
{
    uint16_t prefix[4096];
    byte suffix[4096], stack[4096];
    int clear = 1 << depth, next = clear + 2, size = depth + 1, prev = -1;
    u32 x = 0, y = 0, pass = 0;
    byte first = 0;
    while (y < height) {
        int code = (int)take(&bits, size);
        if (bits.bad || code == clear + 1 || code > next) return 0;
        if (code == clear) {
            next = clear + 2; size = depth + 1; prev = -1;
            continue;
        }
        int k = code, count = 0;
        if (k == next) {
            if (prev < 0) return 0;
            stack[count++] = first;
            k = prev;
        }
        // All dictionary entries refer to a lower code in this generation.
        while (k >= clear + 2) {
            stack[count++] = suffix[k];
            k = prefix[k];
        }
        stack[count++] = first = (byte)k;
        if (prev >= 0 && next < 4096) {
            prefix[next] = (uint16_t)prev;
            suffix[next++] = first;
            if (next == (1 << size) && size < 12) ++size;
        }
        prev = code;
        while (count) {
            int index = stack[--count];
            if (index >= colors || y >= height) return 0;
            byte *pixel = im->rgba + ((top+y)*im->w+left+x)*4;
            memcpy(pixel,palette+3*index,3);
            pixel[3] = index == transparent ? 0 : 255;
            if (++x == width) {
                x = 0;
                if (!interlaced) ++y;
                else {
                    static const u32 starts[] = {0,4,2,1}, steps[] = {8,8,4,2};
                    y += steps[pass];
                    while (y >= height && pass < 3) y = starts[++pass];
                }
            }
        }
    }
    return 1;
}

// A still of the first GIF frame suffices for both wallpaper surfaces.
// Compact the sub-blocks in place to avoid allocating a second bitstream.
static void gif_decode(Image *im, byte *data, size_t n)
{
    if (n < 13) return;
    u32 w = le16(data+6), h = le16(data+8);
    int colors = data[10] & 128 ? 2 << (data[10] & 7) : 0;
    int transparent = -1;
    byte *palette = data+13, *end = data+n;
    if (end-palette < colors*3) return;
    byte *p = palette+colors*3;
    while (end-p >= 2 && *p == 0x21) {
        byte label = p[1];
        p += 2;
        if (label == 0xf9 && end-p >= 5 && *p == 4 && (p[1] & 1)) transparent = p[4];
        while (p < end && *p) {
            size_t len = *p++;
            if ((size_t)(end-p) < len) return;
            p += len;
        }
        if (p == end) return;
        ++p;
    }
    if (end-p < 10 || *p != 0x2c) return;
    u32 left = le16(p+1), top = le16(p+3), width = le16(p+5), height = le16(p+7);
    if (!width || !height || left+width > w || top+height > h) return;
    byte flags = p[9];
    p += 10;
    if (flags & 128) {
        colors = 2 << (flags & 7);
        if (end-p < colors*3) return;
        palette = p;
        p += colors*3;
    }
    if (!colors || p == end || *p < 2 || *p > 8) return;
    int depth = *p++;
    byte *stream = p, *out = p;
    while (p < end && *p) {
        size_t len = *p++;
        if ((size_t)(end-p) < len) return;
        memmove(out,p,len);
        out += len;
        p += len;
    }
    if (p == end || out == stream || !alloc_image(im,w,h)) return;
    if (width != w || height != h) memset(im->rgba,0,pixels(w,h));
    Bits bits = {.p = stream, .end = out};
    if (!gif_frame(im,bits,depth,palette,colors,transparent,left,top,width,height,flags & 64)) {
        free(im->rgba);
        im->rgba = NULL;
    }
}

/* Alpha-weighted box (area) downscale for thumbnails: every source pixel under a
 * destination pixel contributes by coverage, so large wallpapers shrink without
 * aliasing or blockiness and transparent icon edges keep clean colour. */
static int thumb_scale_area(const Image *im, byte *dst, u32 w, u32 h, double step)
{
    Box *cols = calloc(w, sizeof(Box));
    if (!cols) return 0;
    for (u32 x = 0; x < w; x++) cols[x] = box(x, im->w, w, step);
    for (u32 y = 0; y < h; y++) {
        Box r = box(y, im->h, h, step);
        for (u32 x = 0; x < w; x++, dst += 4) {
            Box c = cols[x];
            float sums[3] = {0}, alpha = 0, total = 0;
            for (u32 j = r.lo; j <= r.hi; j++) {
                const byte *p = im->rgba + 4 * ((size_t)j * im->w + c.lo);
                float vy = j == r.lo ? r.first : j == r.hi ? r.last : 1;
                for (u32 k = c.lo; k <= c.hi; k++, p += 4) {
                    float area = vy * (k == c.lo ? c.first : k == c.hi ? c.last : 1);
                    float wa = area * p[3];
                    sums[0] += p[0] * wa;
                    sums[1] += p[1] * wa;
                    sums[2] += p[2] * wa;
                    alpha += wa;
                    total += area;
                }
            }
            float inv = alpha > 0 ? 1.0f / alpha : 0;
            for (int i = 0; i < 3; i++) {
                float v = sums[i] * inv + 0.5f;
                dst[im->bgra ? 2 - i : i] = (byte)(v > 255 ? 255 : v);
            }
            float a = total > 0 ? alpha / total + 0.5f : 0;
            dst[3] = (byte)(a > 255 ? 255 : a);
        }
    }
    free(cols);
    return 1;
}

static void thumb_scale(const Image *im, byte *dst, u32 w, u32 h)
{
    const double step = fmin((double)im->w / w, (double)im->h / h);
    if (step > 1.0 && thumb_scale_area(im, dst, w, h, step)) return;
    for (u32 y = 0; y < h; y++) {
        Sample r = sample(y, im->h, h, step);
        const byte *a = im->rgba + 4 * im->w * r.lo;
        const byte *b = im->rgba + 4 * im->w * r.hi;
        for (u32 x = 0; x < w; x++, dst += 4) {
            Sample c = sample(x, im->w, w, step);
            for (int i = 0; i < 4; i++) {
                float top = a[c.lo*4+i]*(1-c.f) + a[c.hi*4+i]*c.f;
                float bot = b[c.lo*4+i]*(1-c.f) + b[c.hi*4+i]*c.f;
                dst[im->bgra && i < 3 ? 2-i : i] = (byte)(top*(1-r.f) + bot*r.f + 0.5f);
            }
        }
    }
}

static byte *read_entire_file(const char *path, size_t max_bytes, size_t *out_len)
{
    int file;
    do { file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); } while (file < 0 && errno == EINTR);
    if (file < 0) return NULL;
    struct stat st;
    byte *data = NULL;
    size_t n = 0;
    if (!fstat(file, &st) && S_ISREG(st.st_mode) && st.st_size >= 12 && (size_t)st.st_size <= max_bytes) {
        n = (size_t)st.st_size;
        data = malloc(n);
    }
    if (data) {
        for (size_t pos = 0; pos < n;) {
            ssize_t count = read(file, data + pos, n - pos);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) { free(data); data = NULL; break; }
            pos += (size_t)count;
        }
    }
    close(file);
    if (data) *out_len = n;
    return data;
}

static int mkdir_p(const char *dir)
{
    char tmp[PATH_MAX];
    size_t len = strlen(dir);
    if (!len || len >= sizeof(tmp)) return -1;
    memcpy(tmp, dir, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    return (mkdir(tmp, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int thumb_key_for_real(const char *real, long long fsize, u32 w, u32 h, char out_hex[65])
{
    char input[PATH_MAX + 64];
    int n = snprintf(input, sizeof(input), "%s\n%lld\n%ux%u\n", real, fsize, w, h);
    if (n <= 0 || (size_t)n >= sizeof(input)) return 0;
    if (omarchy_icon_sha256_hex((const byte *)input, (size_t)n, (byte *)out_hex, 65) != 64) return 0;
    out_hex[64] = '\0';
    return 1;
}

/* Exact key formula: sha256_hex("<realpath>\n<size_bytes>\n<w>x<h>\n") (64 lowercase hex chars). */
int32_t omarchy_img_thumb_cache_key(const byte *path, size_t len, u32 w, u32 h,
                                    byte *out_hex, size_t cap)
{
    if (!path || !len || len == SIZE_MAX || memchr(path, 0, len) || !out_hex || cap < 64 || !w || !h)
        return -1;
    char *name = strndup((const char *)path, len);
    if (!name) return -1;
    char real[PATH_MAX];
    char *resolved = realpath(name, real);
    free(name);
    if (!resolved) return -1;
    struct stat st;
    if (stat(real, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    char hex[65];
    if (!thumb_key_for_real(real, (long long)st.st_size, w, h, hex)) return -1;
    memcpy(out_hex, hex, 64);
    return 64;
}

static int extract_theme_slug_basename(const char *real, char *slug, size_t slug_cap,
                                       char *base, size_t base_cap)
{
    const char *p = strstr(real, "/themes/");
    if (!p) return 0;
    p += 8;
    const char *bg = strstr(p, "/backgrounds/");
    if (!bg || bg == p) return 0;
    size_t slen = (size_t)(bg - p);
    if (slen >= slug_cap || memchr(p, '/', slen)) return 0;
    const char *bn = bg + 13;
    size_t blen = strlen(bn);
    if (!blen || blen >= base_cap || strchr(bn, '/')) return 0;
    memcpy(slug, p, slen); slug[slen] = '\0';
    memcpy(base, bn, blen + 1);
    return 1;
}

enum { OMTH_MAGIC = 0x48544D4Fu };
typedef struct { u32 magic, w, h, mtime_lo; } OmthHeader;

static int try_load_cached_thumb_omth(const char *cache_path, u32 w, u32 h, byte *out,
                                      int check_mtime, uint32_t src_mtime_lo)
{
    size_t need = pixels(w, h);
    if (!need) return 0;
    size_t n = 0;
    byte *data = read_entire_file(cache_path, sizeof(OmthHeader) + need + 16, &n);
    if (!data) return 0;
    int ok = 0;
    if (n == sizeof(OmthHeader) + need) {
        OmthHeader hdr;
        memcpy(&hdr, data, sizeof(hdr));
        if (hdr.magic == OMTH_MAGIC && hdr.w == w && hdr.h == h &&
            (!check_mtime || hdr.mtime_lo == src_mtime_lo)) {
            memcpy(out, data + sizeof(hdr), need);
            ok = 1;
        }
    }
    free(data);
    return ok;
}

static int try_load_cached_thumb_jpg(const char *cache_path, u32 w, u32 h, byte *out,
                                     int check_mtime, time_t src_mtime)
{
    if (check_mtime) {
        struct stat cst;
        if (stat(cache_path, &cst) != 0 || cst.st_mtime < src_mtime) return 0;
    }
    size_t n = 0;
    byte *data = read_entire_file(cache_path, 4u * 1024 * 1024, &n);
    if (!data) return 0;
    int ok = 0;
    if (n >= 4 && data[0] == 255 && data[1] == 216) {
        Image im = {0};
        if (jpeg_decode_ex(&im, data, n, w, h, 1, out)) {
            if (im.rgba) {
                /* Never upscale a smaller (e.g. legacy 320x240) cached JPEG into a
                 * Retina thumbnail; fall through to a fresh full-quality decode. */
                if (im.w >= w && im.h >= h) {
                    thumb_scale(&im, out, w, h);
                    ok = 1;
                }
                free(im.rgba);
            } else {
                ok = 1;
            }
        }
    }
    free(data);
    return ok;
}

static atomic_uint g_tmp_seq = 0;

static void write_user_thumb_omth(const char *user_dir, const char *key,
                                  const byte *rgba, u32 w, u32 h, uint32_t mtime_lo)
{
    if (!user_dir[0] || !key[0] || w < 64 || h < 64) return;
    size_t nbytes = pixels(w, h);
    if (!nbytes || mkdir_p(user_dir) != 0) return;
    char tmp_path[PATH_MAX], dst_path[PATH_MAX];
    unsigned seq = atomic_fetch_add(&g_tmp_seq, 1);
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s/%s.omth.tmp.%ld.%u",
                      user_dir, key, (long)getpid(), seq);
    int dn = snprintf(dst_path, sizeof(dst_path), "%s/%s.omth", user_dir, key);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path) || dn <= 0 || (size_t)dn >= sizeof(dst_path)) return;
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    OmthHeader hdr = { OMTH_MAGIC, w, h, mtime_lo };
    int good = 1;
    for (size_t pos = 0; pos < sizeof(hdr);) {
        ssize_t wr = write(fd, (const byte *)&hdr + pos, sizeof(hdr) - pos);
        if (wr < 0 && errno == EINTR) continue;
        if (wr <= 0) { good = 0; break; }
        pos += (size_t)wr;
    }
    for (size_t pos = 0; good && pos < nbytes;) {
        ssize_t wr = write(fd, rgba + pos, nbytes - pos);
        if (wr < 0 && errno == EINTR) continue;
        if (wr <= 0) { good = 0; break; }
        pos += (size_t)wr;
    }
    if (close(fd) != 0) good = 0;
    if (good) {
        if (rename(tmp_path, dst_path) != 0) unlink(tmp_path);
    } else {
        unlink(tmp_path);
    }
}

static void write_user_thumb_cache(const char *user_dir, const char *key,
                                   const byte *rgba, u32 w, u32 h, uint32_t mtime_lo)
{
    if (!user_dir[0] || !key[0] || w < 64 || h < 64) return;
    size_t nbytes = pixels(w, h);
    int has_alpha = 0;
    for (size_t i = 3; i < nbytes; i += 4) {
        if (rgba[i] != 255) { has_alpha = 1; break; }
    }
    if (has_alpha) {
        write_user_thumb_omth(user_dir, key, rgba, w, h, mtime_lo);
        return;
    }
    byte *jpg = NULL;
    unsigned long jpg_len = 0;
    int used_tj = 0;
    if (!jpeg_encode_rgba_q85(rgba, w, h, &jpg, &jpg_len, &used_tj)) return;
    if (mkdir_p(user_dir) == 0) {
        char tmp_path[PATH_MAX], dst_path[PATH_MAX];
        unsigned seq = atomic_fetch_add(&g_tmp_seq, 1);
        int tn = snprintf(tmp_path, sizeof(tmp_path), "%s/%s.tmp.%ld.%u",
                          user_dir, key, (long)getpid(), seq);
        int dn = snprintf(dst_path, sizeof(dst_path), "%s/%s.jpg", user_dir, key);
        if (tn > 0 && (size_t)tn < sizeof(tmp_path) && dn > 0 && (size_t)dn < sizeof(dst_path)) {
            int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
            if (fd >= 0) {
                size_t pos = 0;
                int good = 1;
                while (pos < (size_t)jpg_len) {
                    ssize_t wr = write(fd, jpg + pos, (size_t)jpg_len - pos);
                    if (wr < 0 && errno == EINTR) continue;
                    if (wr <= 0) { good = 0; break; }
                    pos += (size_t)wr;
                }
                if (close(fd) != 0) good = 0;
                if (good) {
                    if (rename(tmp_path, dst_path) != 0) unlink(tmp_path);
                } else {
                    unlink(tmp_path);
                }
            }
        }
    }
    if (used_tj && g_tj.tj_free) g_tj.tj_free(jpg);
    else free(jpg);
}

static void resolve_user_thumb_dir(char out_dir[PATH_MAX], char legacy_dir[PATH_MAX])
{
    out_dir[0] = '\0';
    legacy_dir[0] = '\0';
    const char *xdg = getenv("XDG_CACHE_HOME");
    if (xdg && xdg[0]) {
        int n = snprintf(out_dir, PATH_MAX, "%s/omarchy-shell/thumbs", xdg);
        if (n <= 0 || (size_t)n >= PATH_MAX) out_dir[0] = '\0';
        int ln = snprintf(legacy_dir, PATH_MAX, "%s/omarchy/thumbs", xdg);
        if (ln <= 0 || (size_t)ln >= PATH_MAX) legacy_dir[0] = '\0';
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        int n = snprintf(out_dir, PATH_MAX, "%s/.cache/omarchy-shell/thumbs", home);
        if (n <= 0 || (size_t)n >= PATH_MAX) out_dir[0] = '\0';
        int ln = snprintf(legacy_dir, PATH_MAX, "%s/.cache/omarchy/thumbs", home);
        if (ln <= 0 || (size_t)ln >= PATH_MAX) legacy_dir[0] = '\0';
    }
}

static int decode_image_ex(const byte *path, size_t len, u32 w, u32 h, byte *thumb,
                           const char *sys_override, const char *user_override)
{
    size_t size = pixels(w, h);
    if (!size || !path || !len || len == SIZE_MAX || memchr(path, 0, len)) return -1;
    char *name = strndup((const char *)path, len);
    if (!name) return -1;

    char real[PATH_MAX];
    char key[65] = {0};
    char user_cache_dir[PATH_MAX] = {0};
    char legacy_cache_dir[PATH_MAX] = {0};
    int have_key = 0;
    time_t src_mtime = 0;
    uint32_t src_mtime_lo = 0;
    int check_user_mtime = (user_override == NULL);

    if (thumb && realpath(name, real)) {
        struct stat st;
        if (stat(real, &st) == 0 && S_ISREG(st.st_mode) &&
            thumb_key_for_real(real, (long long)st.st_size, w, h, key)) {
            have_key = 1;
            src_mtime = st.st_mtime;
            src_mtime_lo = (uint32_t)st.st_mtime;
            const char *sys_dir = (sys_override && sys_override[0]) ? sys_override : getenv("OMARCHY_THUMB_CACHE_DIR");
            if (!sys_dir || !sys_dir[0]) sys_dir = "/usr/share/omarchy/thumb-cache";
            char cand[PATH_MAX];
            int cn = snprintf(cand, sizeof(cand), "%s/%s.jpg", sys_dir, key);
            if (cn > 0 && (size_t)cn < sizeof(cand) && try_load_cached_thumb_jpg(cand, w, h, thumb, 0, 0)) {
                free(name);
                return 0;
            }
            {
                /* Prebuilt slug__basename JPEGs are size-agnostic; ones smaller than
                 * w x h are rejected by try_load_cached_thumb_jpg. */
                char slug[128], base[256];
                if (extract_theme_slug_basename(real, slug, sizeof(slug), base, sizeof(base))) {
                    cn = snprintf(cand, sizeof(cand), "%s/%s__%s.jpg", sys_dir, slug, base);
                    if (cn > 0 && (size_t)cn < sizeof(cand) && try_load_cached_thumb_jpg(cand, w, h, thumb, 0, 0)) {
                        free(name);
                        return 0;
                    }
                }
            }
            if (user_override) {
                if (user_override[0] && strlen(user_override) < PATH_MAX)
                    strcpy(user_cache_dir, user_override);
            } else {
                resolve_user_thumb_dir(user_cache_dir, legacy_cache_dir);
            }
            if (user_cache_dir[0]) {
                cn = snprintf(cand, sizeof(cand), "%s/%s.omth", user_cache_dir, key);
                if (cn > 0 && (size_t)cn < sizeof(cand) && try_load_cached_thumb_omth(cand, w, h, thumb, check_user_mtime, src_mtime_lo)) {
                    free(name);
                    return 0;
                }
                cn = snprintf(cand, sizeof(cand), "%s/%s.jpg", user_cache_dir, key);
                if (cn > 0 && (size_t)cn < sizeof(cand) && try_load_cached_thumb_jpg(cand, w, h, thumb, check_user_mtime, src_mtime)) {
                    free(name);
                    return 0;
                }
            }
            if (legacy_cache_dir[0]) {
                cn = snprintf(cand, sizeof(cand), "%s/%s.jpg", legacy_cache_dir, key);
                if (cn > 0 && (size_t)cn < sizeof(cand) && try_load_cached_thumb_jpg(cand, w, h, thumb, check_user_mtime, src_mtime)) {
                    free(name);
                    return 0;
                }
            }
        }
    }

    size_t n = 0;
    byte *data = read_entire_file(name, 256u * 1024 * 1024, &n);
    free(name);
    if (!data) return -1;

    Image im = {0};
    void (*release)(void *) = free;
    if (!memcmp(data, signature, 8)) png_decode(&im, data, n);
    else if (data[0] == 255 && data[1] == 216) jpeg_decode_ex(&im, data, n, w, h, thumb != NULL, NULL);
    else if (!memcmp(data, "BM", 2)) bmp_decode(&im, data, n);
    else if (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6)) gif_decode(&im, data, n);
    else if (!memcmp(data, "RIFF", 4) && !memcmp(data+8, "WEBP", 4))
        webp_decode_ex(&im, data, n, w, h, thumb != NULL, &release);
    free(data);

    int fd = -1;
    if (im.rgba && thumb) {
        thumb_scale(&im, thumb, w, h);
        release(im.rgba);
        if (have_key && user_cache_dir[0]) write_user_thumb_cache(user_cache_dir, key, thumb, w, h, src_mtime_lo);
        fd = 0;
    } else if (im.rgba) {
        byte *dst;
        fd = map_frame(size, &dst);
        if (fd >= 0) {
            int rc = cover(im.rgba, pixels(im.w, im.h), im.w, im.h, dst, size, w, h, im.bgra ? 0 : 2);
            if (munmap(dst, size) || rc) { close(fd); fd = -1; }
        }
        release(im.rgba);
    }
    return fd;
}

int32_t omarchy_img_decode_wallpaper_shm(const byte *path, size_t len, u32 w, u32 h)
{
    return decode_image_ex(path, len, w, h, NULL, NULL, NULL);
}

int32_t omarchy_img_decode_thumb_rgba(const byte *path, size_t len, u32 w, u32 h,
                                      byte *out, size_t cap)
{
    size_t n = pixels(w, h);
    if (!out || !n || n > cap || n > INT32_MAX) return 0;
    return decode_image_ex(path, len, w, h, out, NULL, NULL) == 0 ? (int32_t)n : 0;
}

int32_t omarchy_img_decode_thumb_rgba_in(const byte *path, size_t len, u32 w, u32 h,
                                         const byte *sys_dir, size_t sys_len,
                                         const byte *user_dir, size_t user_len,
                                         byte *out, size_t cap)
{
    size_t n = pixels(w, h);
    if (!out || !n || n > cap || n > INT32_MAX) return 0;
    char sys_buf[PATH_MAX] = {0}, usr_buf[PATH_MAX] = {0};
    if (sys_dir && sys_len > 0) {
        if (sys_len >= sizeof(sys_buf) || memchr(sys_dir, 0, sys_len)) return 0;
        memcpy(sys_buf, sys_dir, sys_len);
    }
    if (user_dir && user_len > 0) {
        if (user_len >= sizeof(usr_buf) || memchr(user_dir, 0, user_len)) return 0;
        memcpy(usr_buf, user_dir, user_len);
    }
    return decode_image_ex(path, len, w, h, out, sys_buf, usr_buf) == 0 ? (int32_t)n : 0;
}

/* Pre-blurred wallpaper strips for the 60 FPS glassy menubar (1024x32 RGBA x2).
 * 1024 texels span a 2048 px wide Retina output at 2 px per texel, so the strip
 * no longer stair-steps under bilinear magnification. The box radii (24 x 4
 * texels, two passes) keep the same physical blur as the earlier 256x16 strip
 * with its 6 x 2 radii. Each strip is 128 KiB; the memfd holds top then bottom. */

enum { BAR_BLUR_W = 1024, BAR_BLUR_H = 32, BAR_BLUR_BYTES = BAR_BLUR_W * BAR_BLUR_H * 4,
       BAR_BLUR_RX = 24, BAR_BLUR_RY = 4 };

static float srgb_linear_u8(u32 v)
{
    float c = (float)v / 255.0f;
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static void box_blur_2pass(byte *buf, byte *tmp, int w, int h, int rx, int ry)
{
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) {
            const byte *row = buf + (size_t)y * w * 4;
            byte *out = tmp + (size_t)y * w * 4;
            int sum[3] = {0, 0, 0};
            int win = rx * 2 + 1;
            for (int k = -rx; k <= rx; k++) {
                int x = k < 0 ? 0 : k >= w ? w - 1 : k;
                sum[0] += row[x*4 + 0];
                sum[1] += row[x*4 + 1];
                sum[2] += row[x*4 + 2];
            }
            for (int x = 0; x < w; x++) {
                out[x*4 + 0] = (byte)((sum[0] + win / 2) / win);
                out[x*4 + 1] = (byte)((sum[1] + win / 2) / win);
                out[x*4 + 2] = (byte)((sum[2] + win / 2) / win);
                out[x*4 + 3] = 255;
                int x_out = x - rx < 0 ? 0 : x - rx;
                int x_in = x + rx + 1 >= w ? w - 1 : x + rx + 1;
                sum[0] += row[x_in*4 + 0] - row[x_out*4 + 0];
                sum[1] += row[x_in*4 + 1] - row[x_out*4 + 1];
                sum[2] += row[x_in*4 + 2] - row[x_out*4 + 2];
            }
        }
        for (int x = 0; x < w; x++) {
            int sum[3] = {0, 0, 0};
            int win = ry * 2 + 1;
            for (int k = -ry; k <= ry; k++) {
                int y = k < 0 ? 0 : k >= h ? h - 1 : k;
                const byte *p = tmp + ((size_t)y * w + x) * 4;
                sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2];
            }
            for (int y = 0; y < h; y++) {
                byte *dst = buf + ((size_t)y * w + x) * 4;
                dst[0] = (byte)((sum[0] + win / 2) / win);
                dst[1] = (byte)((sum[1] + win / 2) / win);
                dst[2] = (byte)((sum[2] + win / 2) / win);
                dst[3] = 255;
                int y_out = y - ry < 0 ? 0 : y - ry;
                int y_in = y + ry + 1 >= h ? h - 1 : y + ry + 1;
                const byte *p_out = tmp + ((size_t)y_out * w + x) * 4;
                const byte *p_in = tmp + ((size_t)y_in * w + x) * 4;
                sum[0] += p_in[0] - p_out[0];
                sum[1] += p_in[1] - p_out[1];
                sum[2] += p_in[2] - p_out[2];
            }
        }
    }
}

static void downsample_bar_strip(const byte *src, u32 sw, u32 sh, u32 y_start, u32 strip_h,
                                 byte *dst, u32 *out_rgb, u32 *out_luma_x1000)
{
    uint64_t tot_r = 0, tot_g = 0, tot_b = 0;
    for (u32 oy = 0; oy < BAR_BLUR_H; oy++) {
        u32 sy0 = y_start + (u32)(((uint64_t)oy * strip_h) / BAR_BLUR_H);
        u32 sy1 = y_start + (u32)(((uint64_t)(oy + 1) * strip_h) / BAR_BLUR_H);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (u32 ox = 0; ox < BAR_BLUR_W; ox++) {
            u32 sx0 = (u32)(((uint64_t)ox * sw) / BAR_BLUR_W);
            u32 sx1 = (u32)(((uint64_t)(ox + 1) * sw) / BAR_BLUR_W);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
            for (u32 sy = sy0; sy < sy1; sy++) {
                const byte *row = src + ((size_t)sy * sw + sx0) * 4;
                for (u32 sx = sx0; sx < sx1; sx++, row += 4) {
                    sb += row[0];
                    sg += row[1];
                    sr += row[2];
                    cnt++;
                }
            }
            byte r = (byte)((sr + cnt / 2) / cnt);
            byte g = (byte)((sg + cnt / 2) / cnt);
            byte b = (byte)((sb + cnt / 2) / cnt);
            byte *out = dst + ((size_t)oy * BAR_BLUR_W + ox) * 4;
            out[0] = r; out[1] = g; out[2] = b; out[3] = 255;
            tot_r += r; tot_g += g; tot_b += b;
        }
    }
    const uint64_t npix = BAR_BLUR_W * BAR_BLUR_H;
    u32 ar = (u32)((tot_r + npix / 2) / npix);
    u32 ag = (u32)((tot_g + npix / 2) / npix);
    u32 ab = (u32)((tot_b + npix / 2) / npix);
    *out_rgb = (ar << 16) | (ag << 8) | ab;
    float lum = 0.2126f * srgb_linear_u8(ar) + 0.7152f * srgb_linear_u8(ag) + 0.0722f * srgb_linear_u8(ab);
    int l1000 = (int)(lum * 1000.0f + 0.5f);
    *out_luma_x1000 = l1000 < 0 ? 0u : l1000 > 1000 ? 1000u : (u32)l1000;
}

int32_t omarchy_img_create_bar_blur_shm(int src_fd, u32 sw, u32 sh, u32 bar_phys_h,
                                        u32 *out_stats, size_t stats_len)
{
    if (!sw || !sh || !pixels(sw, sh) || !out_stats || stats_len < 4) return -1;
    const byte *src = read_frame(src_fd, pixels(sw, sh));
    if (!src) return -1;
    byte *dst = NULL;
    size_t total = (size_t)BAR_BLUR_BYTES * 2;
    int fd = map_frame(total, &dst);
    if (fd < 0) {
        munmap((void *)src, pixels(sw, sh));
        return -1;
    }
    byte *tmp = malloc(BAR_BLUR_BYTES);
    if (!tmp) {
        munmap(dst, total);
        close(fd);
        munmap((void *)src, pixels(sw, sh));
        return -1;
    }
    u32 strip_h = bar_phys_h;
    if (strip_h == 0) strip_h = 68;
    if (strip_h > sh) strip_h = sh;

    downsample_bar_strip(src, sw, sh, 0, strip_h, dst, &out_stats[0], &out_stats[2]);
    box_blur_2pass(dst, tmp, BAR_BLUR_W, BAR_BLUR_H, BAR_BLUR_RX, BAR_BLUR_RY);

    u32 bot_y = sh - strip_h;
    downsample_bar_strip(src, sw, sh, bot_y, strip_h, dst + BAR_BLUR_BYTES, &out_stats[1], &out_stats[3]);
    box_blur_2pass(dst + BAR_BLUR_BYTES, tmp, BAR_BLUR_W, BAR_BLUR_H, BAR_BLUR_RX, BAR_BLUR_RY);

    free(tmp);
    munmap((void *)src, pixels(sw, sh));
    if (munmap(dst, total) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// Progress is elapsed time / 840 ms. Keep the same floating-point operations
// in the reference renderer and the two independent buffer timelines.
static float wipe_spread(int w, int h, float t)
{
    float f = 1.0f - t;
    return (w * .5f + .18f * h * .5f + 4.0f) * (1.0f - f*f*f);
}

static float wipe_center(int w, int h, int y)
{
    return w * .5f - .18f * (y + .5f - h * .5f);
}

static u32 wipe_pixel(u32 old, u32 next, float distance)
{
    if (distance <= -1.25f) return old;
    if (distance >= 1.25f) return next;
    float alpha = (distance + 1.25f) * .4f;
    u32 v = 0;
    for (int k = 0; k < 32; k += 8) {
        float a = (old >> k) & 255, b = (next >> k) & 255;
        v |= (u32)(a + (b-a)*alpha + .5f) << k;
    }
    return v;
}

void omarchy_img_wipe_render_full(const u32 *old, const u32 *next, u32 *dst,
                                  int w, int h, float t)
{
    if (t <= 0 || t >= 1) { memcpy(dst, t <= 0 ? old : next, pixels(w,h)); return; }
    float spread = wipe_spread(w,h,t);
    for (int y = 0; y < h; y++) {
        float cx = wipe_center(w,h,y);
        for (int x = 0; x < w; x++) {
            int i = y*w+x;
            dst[i] = wipe_pixel(old[i], next[i], spread - fabsf(x+.5f-cx));
        }
    }
}

static int clipped(int x, int w) { return x < 0 ? 0 : x > w ? w : x; }

// dst already contains the preceding frame for this particular slot. Only
// visit its two advancing edges, using contiguous copies for solid spans.
void omarchy_img_wipe_step(const u32 *old, const u32 *next, u32 *dst, int w, int h,
                           float prev, float cur, int *damage)
{
    memset(damage, 0, 4*sizeof(int));
    if (cur <= prev || cur <= 0 || prev >= 1) return;
    float before = prev <= 0 ? 0 : wipe_spread(w,h,prev);
    float spread = wipe_spread(w,h,cur >= 1 ? 1 : cur);
    int xmin = w, xmax = 0, ymin = h, ymax = 0;
    for (int y = 0; y < h; y++) {
        float cx = wipe_center(w,h,y);
        int outer_l = clipped((int)floorf(cx-spread-2), w);
        int outer_r = clipped((int)ceilf(cx+spread+2), w);
        int left_end = clipped((int)ceilf(cx-before+2), w);
        int right_start = clipped((int)floorf(cx+before-2), w);
        int merged = left_end >= right_start;
        int solid_l = clipped((int)ceilf(cx-spread+1.25f), w);
        int solid_r = clipped((int)floorf(cx+spread-1.25f), w);
        for (int side = 0; side < (merged ? 1 : 2); side++) {
            int a = side ? right_start : outer_l;
            int b = side || merged ? outer_r : left_end;
            int row = y*w;
            int lo = w, hi = 0;
            for (int x = a; x < b;) {
                if (x >= solid_l && x < solid_r) {
                    int end = b < solid_r ? b : solid_r;
                    int last = end;
                    while (x < last && dst[row+x] == next[row+x]) x++;
                    while (x < last && dst[row+last-1] == next[row+last-1]) last--;
                    if (x < last) {
                        memcpy(dst+row+x, next+row+x, 4*(last-x));
                        if (x < lo) lo = x;
                        hi = last;
                    }
                    x = end;
                } else {
                    int i = row+x;
                    u32 value = wipe_pixel(old[i], next[i], spread - fabsf(x+.5f-cx));
                    if (value != dst[i]) {
                        dst[i] = value;
                        if (x < lo) lo = x;
                        hi = x+1;
                    }
                    x++;
                }
            }
            if (hi > lo) {
                if (lo < xmin) xmin = lo;
                if (hi > xmax) xmax = hi;
                if (y < ymin) ymin = y;
                ymax = y+1;
            }
        }
    }
    if (xmax > xmin) {
        damage[0] = xmin; damage[1] = ymin;
        damage[2] = xmax-xmin; damage[3] = ymax-ymin;
    }
}

// Blood slices also carry element counts. Keep the raw C API independent.
static int wipe_valid(size_t on, size_t nn, size_t dn, u32 w, u32 h)
{
    size_t n = pixels(w,h)/4;
    return n && on >= n && nn >= n && dn >= n;
}

int omarchy_img_wipe_render_full_checked(const u32 *old, size_t on, const u32 *next, size_t nn,
                                         u32 *dst, size_t dn, u32 w, u32 h, float t)
{
    if (!wipe_valid(on,nn,dn,w,h) || !isfinite(t)) return -1;
    omarchy_img_wipe_render_full(old,next,dst,w,h,t);
    return 0;
}

int omarchy_img_wipe_step_checked(const u32 *old, size_t on, const u32 *next, size_t nn,
                                  u32 *dst, size_t dn, u32 w, u32 h, float prev, float cur,
                                  int *damage, size_t n)
{
    if (!wipe_valid(on,nn,dn,w,h) || n < 4 || !isfinite(prev) || !isfinite(cur) || prev > cur) return -1;
    omarchy_img_wipe_step(old,next,dst,w,h,prev,cur,damage);
    return 0;
}

typedef struct {
    u32 w, h;
    int fd[2];
    const u32 *old, *next;
    byte *slot[2];
    float progress[2];
} Wipe;

void omarchy_img_wipe_free(uint64_t handle)
{
    Wipe *p = (Wipe *)(uintptr_t)handle;
    if (!p) return;
    size_t n = pixels(p->w,p->h);
    if (p->old) munmap((void *)p->old,n);
    if (p->next) munmap((void *)p->next,n);
    for (int i = 0; i < 2; i++) {
        if (p->fd[i] < 0) continue;
        munmap(p->slot[i],n);
        close(p->fd[i]);
    }
    free(p);
}

int omarchy_img_dup_frame(int fd) { return fcntl(fd, F_DUPFD_CLOEXEC, 0); }

// Seed both reusable images once on the decoder thread. The input mappings
// keep the files alive independently of display-side cancellation.
uint64_t omarchy_img_wipe_create(int old_fd, int next_fd, u32 w, u32 h)
{
    Wipe *p = calloc(1,sizeof(*p));
    if (!p) return 0;
    p->w = w; p->h = h;
    p->fd[0] = p->fd[1] = -1;
    size_t n = pixels(w,h);
    p->old = (const u32 *)read_frame(old_fd,n);
    p->next = (const u32 *)read_frame(next_fd,n);
    if (!p->old || !p->next) goto fail;
    for (int i = 0; i < 2; i++) {
        p->fd[i] = map_frame(n,&p->slot[i]);
        if (p->fd[i] < 0) goto fail;
        memcpy(p->slot[i],p->old,n);
    }
    return (uintptr_t)p;
fail:
    omarchy_img_wipe_free((uintptr_t)p);
    return 0;
}

int omarchy_img_wipe_fd(uint64_t handle, u32 slot)
{
    Wipe *p = (Wipe *)(uintptr_t)handle;
    return p && slot < 2 ? p->fd[slot] : -1;
}

int omarchy_img_wipe_advance(uint64_t handle, u32 slot, float t, int *damage, size_t n)
{
    Wipe *p = (Wipe *)(uintptr_t)handle;
    if (!p || slot > 1 || n < 4 || !isfinite(t) || t < p->progress[slot]) return -1;
    omarchy_img_wipe_step(p->old,p->next,(u32 *)p->slot[slot],p->w,p->h,p->progress[slot],t,damage);
    p->progress[slot] = t;
    return 0;
}

/* Pre-baked .omwall standardized wallpaper format ("OMWL" v1):
 *   [0..64)          64-byte little-endian header (16 x uint32_t)
 *   [top_off..)      blur_w x blur_h RGBA8888 pre-blurred top bar strip
 *   [bot_off..)      blur_w x blur_h RGBA8888 pre-blurred bottom bar strip
 *                    (1024x32 today; older caches carry 256x16 and are resampled)
 *   [fast_off..+len) fast_w x fast_h BGRA8888 raw instant preview (~768 KiB)
 *   [jpeg_off..+len) full_w x full_h baseline Q90 4:2:0 JPEG
 */
enum { OMWALL_MAGIC = 0x4C574D4Fu, OMWALL_VERSION = 1u };

typedef struct {
    u32 magic, version;
    u32 full_w, full_h;
    u32 fast_w, fast_h;
    u32 blur_w, blur_h;
    u32 fast_off, fast_len;
    u32 jpeg_off, jpeg_len;
    u32 top_blur_off, bot_blur_off;
    u32 avg_bgra, reserved;
} OmWallHeader;

static int pread_all(int fd, byte *dst, size_t len, off_t off)
{
    size_t got = 0;
    while (got < len) {
        ssize_t n = pread(fd, dst + got, len - got, off + (off_t)got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        got += (size_t)n;
    }
    return 1;
}

static int omwall_resolve(const byte *path, size_t len, u32 w, u32 h, char out_path[PATH_MAX])
{
    if (!path || !len || len == SIZE_MAX || memchr(path, 0, len) || !w || !h) return 0;
    char *name = strndup((const char *)path, len);
    if (!name) return 0;
    char real[PATH_MAX];
    char *resolved = realpath(name, real);
    free(name);
    if (!resolved) return 0;
    struct stat st;
    if (stat(real, &st) != 0 || !S_ISREG(st.st_mode)) return 0;

    char input[PATH_MAX + 64];
    int n = snprintf(input, sizeof(input), "%s\n%lld\n", real, (long long)st.st_size);
    if (n <= 0 || (size_t)n >= sizeof(input)) return 0;
    char hex[65];
    if (omarchy_icon_sha256_hex((const byte *)input, (size_t)n, (byte *)hex, 65) != 64) return 0;
    hex[64] = '\0';

    const char *sys_dir = getenv("OMARCHY_WALL_CACHE_DIR");
    if (!sys_dir || !sys_dir[0]) sys_dir = "/usr/share/omarchy/wall-cache";
    int cn = snprintf(out_path, PATH_MAX, "%s/%s_%ux%u.omwall", sys_dir, hex, w, h);
    if (cn > 0 && (size_t)cn < PATH_MAX && access(out_path, R_OK) == 0) return 1;

    const char *xdg = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    if (xdg && xdg[0]) {
        cn = snprintf(out_path, PATH_MAX, "%s/omarchy/wall-cache/%s_%ux%u.omwall", xdg, hex, w, h);
        if (cn > 0 && (size_t)cn < PATH_MAX && access(out_path, R_OK) == 0) return 1;
    } else if (home && home[0]) {
        cn = snprintf(out_path, PATH_MAX, "%s/.cache/omarchy/wall-cache/%s_%ux%u.omwall", home, hex, w, h);
        if (cn > 0 && (size_t)cn < PATH_MAX && access(out_path, R_OK) == 0) return 1;
    }
    return 0;
}

static void strip_rgb_luma(const byte *rgba, u32 *out_rgb, u32 *out_luma_x1000)
{
    uint64_t sr = 0, sg = 0, sb = 0;
    const uint64_t npix = BAR_BLUR_W * BAR_BLUR_H;
    for (uint64_t i = 0; i < npix; i++) {
        sr += rgba[i * 4 + 0];
        sg += rgba[i * 4 + 1];
        sb += rgba[i * 4 + 2];
    }
    u32 ar = (u32)((sr + npix / 2) / npix);
    u32 ag = (u32)((sg + npix / 2) / npix);
    u32 ab = (u32)((sb + npix / 2) / npix);
    *out_rgb = (ar << 16) | (ag << 8) | ab;
    float lum = 0.2126f * srgb_linear_u8(ar) + 0.7152f * srgb_linear_u8(ag) + 0.0722f * srgb_linear_u8(ab);
    int l1000 = (int)(lum * 1000.0f + 0.5f);
    *out_luma_x1000 = l1000 < 0 ? 0u : l1000 > 1000 ? 1000u : (u32)l1000;
}

enum { OMWALL_BLUR_MAX_W = 2048, OMWALL_BLUR_MAX_H = 64 };

// Bilinear resample of a cached strip of any size to BAR_BLUR_W x BAR_BLUR_H.
// Strips are already blurred, so magnifying an older 256x16 strip adds no edges.
static void resample_bar_strip(const byte *src, u32 bw, u32 bh, byte *dst)
{
    for (u32 oy = 0; oy < BAR_BLUR_H; oy++) {
        float fy = ((float)oy + 0.5f) * (float)bh / (float)BAR_BLUR_H - 0.5f;
        if (fy < 0.0f) fy = 0.0f;
        u32 y0 = (u32)fy, y1 = y0 + 1 < bh ? y0 + 1 : bh - 1;
        float ty = fy - (float)y0;
        for (u32 ox = 0; ox < BAR_BLUR_W; ox++) {
            float fx = ((float)ox + 0.5f) * (float)bw / (float)BAR_BLUR_W - 0.5f;
            if (fx < 0.0f) fx = 0.0f;
            u32 x0 = (u32)fx, x1 = x0 + 1 < bw ? x0 + 1 : bw - 1;
            float tx = fx - (float)x0;
            const byte *a = src + ((size_t)y0 * bw + x0) * 4, *b = src + ((size_t)y0 * bw + x1) * 4;
            const byte *c = src + ((size_t)y1 * bw + x0) * 4, *d = src + ((size_t)y1 * bw + x1) * 4;
            byte *out = dst + ((size_t)oy * BAR_BLUR_W + ox) * 4;
            for (int k = 0; k < 3; k++) {
                float top = (float)a[k] + ((float)b[k] - (float)a[k]) * tx;
                float bot = (float)c[k] + ((float)d[k] - (float)c[k]) * tx;
                float v = top + (bot - top) * ty + 0.5f;
                out[k] = (byte)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
            }
            out[3] = 255;
        }
    }
}

// Reads one cached strip into dst (BAR_BLUR_BYTES), resampling other sizes.
static int omwall_read_strip(int fd, const OmWallHeader *hdr, u32 off, byte *dst)
{
    if (hdr->blur_w == BAR_BLUR_W && hdr->blur_h == BAR_BLUR_H)
        return pread_all(fd, dst, BAR_BLUR_BYTES, (off_t)off);
    size_t len = (size_t)hdr->blur_w * hdr->blur_h * 4;
    byte *raw = malloc(len);
    if (!raw) return 0;
    int ok = pread_all(fd, raw, len, (off_t)off);
    if (ok) resample_bar_strip(raw, hdr->blur_w, hdr->blur_h, dst);
    free(raw);
    return ok;
}

int32_t omarchy_img_resample_bar_strip(const byte *src, size_t len, u32 bw, u32 bh, byte *dst, size_t dst_len)
{
    if (!src || !dst || !bw || !bh || bw > OMWALL_BLUR_MAX_W || bh > OMWALL_BLUR_MAX_H ||
        len < (size_t)bw * bh * 4 || dst_len < BAR_BLUR_BYTES) return 0;
    resample_bar_strip(src, bw, bh, dst);
    return 1;
}

static int omwall_read_header(int fd, u32 w, u32 h, OmWallHeader *hdr, off_t *file_sz)
{
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < (off_t)sizeof(*hdr)) return 0;
    if (!pread_all(fd, (byte *)hdr, sizeof(*hdr), 0)) return 0;
    if (hdr->magic != OMWALL_MAGIC || hdr->version != OMWALL_VERSION) return 0;
    if (hdr->full_w != w || hdr->full_h != h) return 0;
    if (!hdr->blur_w || !hdr->blur_h || hdr->blur_w > OMWALL_BLUR_MAX_W || hdr->blur_h > OMWALL_BLUR_MAX_H) return 0;
    size_t fl = pixels(hdr->fast_w, hdr->fast_h);
    if (!fl || hdr->fast_len != fl || hdr->fast_len > 4u * 1024u * 1024u) return 0;
    off_t strip = (off_t)hdr->blur_w * hdr->blur_h * 4;
    if ((off_t)hdr->top_blur_off + strip > st.st_size) return 0;
    if ((off_t)hdr->bot_blur_off + strip > st.st_size) return 0;
    if ((off_t)hdr->fast_off + (off_t)hdr->fast_len > st.st_size) return 0;
    if (hdr->jpeg_len == 0 || (off_t)hdr->jpeg_off + (off_t)hdr->jpeg_len > st.st_size) return 0;
    if (file_sz) *file_sz = st.st_size;
    return 1;
}

static int omarchy_img_decode_omwall_full(int fd, const OmWallHeader *hdr)
{
    u32 w = hdr->full_w, h = hdr->full_h;
    size_t out_size = pixels(w, h);
    if (!out_size || hdr->jpeg_len > 32u * 1024u * 1024u) return -1;
    byte *jpg = malloc(hdr->jpeg_len);
    if (!jpg) return -1;
    int ok = pread_all(fd, jpg, hdr->jpeg_len, (off_t)hdr->jpeg_off);
    if (!ok) { free(jpg); return -1; }

    byte *dst = NULL;
    int out_fd = map_frame(out_size, &dst);
    if (out_fd < 0) { free(jpg); return -1; }

    Image im = {0};
    int dec_ok = jpeg_decode_ex(&im, jpg, hdr->jpeg_len, w, h, 0, dst);
    free(jpg);
    if (dec_ok && im.rgba) {
        int rc = cover(im.rgba, pixels(im.w, im.h), im.w, im.h, dst, out_size, w, h, im.bgra ? 0 : 2);
        free(im.rgba);
        if (rc != 0) dec_ok = 0;
    }
    if (munmap(dst, out_size) != 0 || !dec_ok) {
        close(out_fd);
        return -1;
    }
    return out_fd;
}

int32_t omarchy_img_load_omwall_full_with_bars(const byte *path, size_t len, u32 w, u32 h,
                                              int32_t *out_fds, size_t fds_len,
                                              u32 *stats, size_t stats_len)
{
    if (!out_fds || fds_len < 2 || !stats || stats_len < 4) return 0;
    out_fds[0] = out_fds[1] = -1;
    char cache_path[PATH_MAX];
    if (!omwall_resolve(path, len, w, h, cache_path)) return 0;
    int fd = open(cache_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    OmWallHeader hdr;
    if (!omwall_read_header(fd, w, h, &hdr, NULL)) { close(fd); return 0; }

    byte *bars = NULL;
    size_t size = 2 * BAR_BLUR_BYTES;
    int bar_fd = map_frame(size, &bars);
    if (bar_fd < 0) { close(fd); return 0; }
    int ok = omwall_read_strip(fd, &hdr, hdr.top_blur_off, bars)
          && omwall_read_strip(fd, &hdr, hdr.bot_blur_off, bars + BAR_BLUR_BYTES);
    if (ok) {
        strip_rgb_luma(bars, &stats[0], &stats[2]);
        strip_rgb_luma(bars + BAR_BLUR_BYTES, &stats[1], &stats[3]);
    }
    if (munmap(bars, size) != 0 || !ok) { close(bar_fd); close(fd); return 0; }

    int full_fd = omarchy_img_decode_omwall_full(fd, &hdr);
    close(fd);
    if (full_fd < 0) { close(bar_fd); return 0; }
    out_fds[0] = full_fd;
    out_fds[1] = bar_fd;
    return 1;
}

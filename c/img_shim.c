// CPU-only wallpaper frames. No graphics context or GPU allocation.
#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef uint8_t byte;
typedef uint32_t u32;
extern int32_t omarchy_os_memfd_create(const byte *, size_t);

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

static int png_decode(Image *im, const byte *p, size_t n)
{
    void *lib = dlopen("libpng16.so.16", RTLD_LAZY | RTLD_LOCAL);
    if (lib) {
        struct {
            void *opaque;
            u32 version, w, h, format, flags, colors, error;
            char message[64];
        } png = { .version = 1 };
        int (*begin)(void *, const void *, size_t) = dlsym(lib, "png_image_begin_read_from_memory");
        int (*finish)(void *, const void *, void *, int, void *) = dlsym(lib, "png_image_finish_read");
        void (*release)(void *) = dlsym(lib, "png_image_free");
        int ok = 0;
        if (begin && finish && release && begin(&png, p, n)) {
            png.format = 3; // PNG_FORMAT_RGBA
            if (alloc_image(im, png.w, png.h)) ok = finish(&png, NULL, im->rgba, 0, NULL);
            release(&png);
        }
        dlclose(lib);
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

static int jpeg_read(void *lib, int version, Image *im, const byte *data, size_t n, Jpeg *j)
{
    void *(*errors)(void *) = dlsym(lib, "jpeg_std_error");
    void (*create)(Jpeg *, int, size_t) = dlsym(lib, "jpeg_CreateDecompress");
    void (*source)(Jpeg *, const byte *, unsigned long) = dlsym(lib, "jpeg_mem_src");
    int (*header)(Jpeg *, int) = dlsym(lib, "jpeg_read_header");
    int (*start)(Jpeg *) = dlsym(lib, "jpeg_start_decompress");
    u32 (*read_row)(Jpeg *, byte **, u32) = dlsym(lib, "jpeg_read_scanlines");
    void (*destroy)(Jpeg *) = dlsym(lib, "jpeg_destroy_decompress");
    if (!errors || !create || !source || !header || !start || !read_row || !destroy) return 0;
    struct { void (*fatal)(Jpeg *); uint64_t rest[40]; } err;
    jmp_buf jump;
    j->err = errors(&err); err.fatal = jpeg_error; j->jump = &jump;
    if (setjmp(jump)) {
        if (j->mem) destroy(j);
        free(im->rgba); im->rgba = NULL;
        return 0;
    }
    size_t size = sizeof(void *) == 4 ? (version == 80 ? 488 : 464) : (version == 80 ? 656 : 632);
    create(j, version, size);
    source(j, data, n);
    if (header(j, 1) != 1 || !alloc_image(im, j->w, j->h)) jpeg_error(j);
    j->output = 2; // JCS_RGB
    if (!start(j)) jpeg_error(j);
    for (u32 y = 0; y < im->h; y++) {
        byte *row = im->rgba + y * im->w * 4;
        if (read_row(j, &row, 1) != 1) jpeg_error(j);
        for (u32 x = im->w; x--;) {
            memmove(row + x*4, row + x*3, 3);
            row[x*4+3] = 255;
        }
    }
    destroy(j);
    return 1;
}

static int turbo_decode(Image *im, const byte *data, size_t n)
{
    void *lib = dlopen("libturbojpeg.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return 0;
    void *(*init)(void) = dlsym(lib, "tjInitDecompress");
    int (*header)(void *, const byte *, unsigned long, int *, int *, int *, int *) =
        dlsym(lib, "tjDecompressHeader3");
    int (*decode)(void *, const byte *, unsigned long, byte *, int, int, int, int, int) =
        dlsym(lib, "tjDecompress2");
    int (*destroy)(void *) = dlsym(lib, "tjDestroy");
    void *ctx = init && header && decode && destroy ? init() : NULL;
    int w, h, sampling, space, ok = 0;
    if (ctx) {
        // TJPF_BGRA guarantees an opaque high byte, unlike TJPF_BGRX.
        if (!header(ctx, data, n, &w, &h, &sampling, &space) && w > 0 && h > 0 &&
            alloc_image(im, w, h)) {
            ok = !decode(ctx, data, n, im->rgba, w, 0, h, 8, 0);
            if (ok) im->bgra = 1;
            else { free(im->rgba); im->rgba = NULL; }
        }
        destroy(ctx);
    }
    dlclose(lib);
    return ok;
}

static int jpeg_decode(Image *im, const byte *data, size_t n)
{
    if (turbo_decode(im, data, n)) return 1;
    const char *names[] = { "libjpeg.so.8", "libjpeg.so.62", "libjpeg.so" };
    for (int i = 0; i < 3; i++) {
        void *lib = dlopen(names[i], RTLD_LAZY | RTLD_LOCAL);
        if (!lib) continue;
        Jpeg j = {0};
        int ok = jpeg_read(lib, i ? 62 : 80, im, data, n, &j);
        if (!ok && i == 2) {
            memset(&j, 0, sizeof(j));
            ok = jpeg_read(lib, 80, im, data, n, &j);
        }
        dlclose(lib);
        if (ok) return 1;
    }
    return 0;
}

int32_t omarchy_img_decode_wallpaper_shm(const byte *path, size_t len, u32 w, u32 h)
{
    size_t size = pixels(w, h);
    if (!size || !path || !len || len == SIZE_MAX || memchr(path, 0, len)) return -1;
    char *name = strndup((const char *)path, len);
    if (!name) return -1;
    int file;
    do { file = open(name, O_RDONLY | O_CLOEXEC | O_NONBLOCK); } while (file < 0 && errno == EINTR);
    free(name);
    if (file < 0) return -1;
    struct stat st;
    byte *data = NULL;
    size_t n = 0;
    if (!fstat(file, &st) && S_ISREG(st.st_mode) && st.st_size >= 12 && st.st_size <= 256*1024*1024) {
        n = st.st_size;
        data = malloc(n);
    }
    if (data) {
        for (size_t pos = 0; pos < n;) {
            ssize_t count = read(file, data + pos, n - pos);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) { free(data); data = NULL; break; }
            pos += count;
        }
    }
    close(file);
    if (!data) return -1;
    Image im = {0};
    void *lib = NULL;
    void (*release)(void *) = free;
    if (!memcmp(data, signature, 8)) png_decode(&im, data, n);
    else if (data[0] == 255 && data[1] == 216) jpeg_decode(&im, data, n);
    else if (!memcmp(data, "RIFF", 4) && !memcmp(data+8, "WEBP", 4)) {
        const char *names[] = { "libwebp.so.7", "libwebp.so.6", "libwebp.so" };
        for (int i = 0; i < 3 && !lib; i++) lib = dlopen(names[i], RTLD_LAZY | RTLD_LOCAL);
        if (lib) {
            byte *(*decode)(const byte *, size_t, int *, int *) = dlsym(lib, "WebPDecodeRGBA");
            int (*info)(const byte *, size_t, int *, int *) = dlsym(lib, "WebPGetInfo");
            release = dlsym(lib, "WebPFree");
            int sw = 0, sh = 0;
            if (decode && release && info && info(data, n, &sw, &sh) &&
                pixels(sw, sh) && pixels(sw, sh) <= 256u*1024*1024) {
                im.rgba = decode(data, n, &sw, &sh);
                im.w = sw; im.h = sh;
            }
        }
    }
    free(data);
    int fd = -1;
    if (im.rgba) {
        byte *dst;
        fd = map_frame(size, &dst);
        if (fd >= 0) {
            int rc = cover(im.rgba, pixels(im.w, im.h), im.w, im.h, dst, size, w, h, im.bgra ? 0 : 2);
            if (munmap(dst, size) || rc) { close(fd); fd = -1; }
        }
        release(im.rgba);
    }
    if (lib) dlclose(lib);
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

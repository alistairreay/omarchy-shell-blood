#define _GNU_SOURCE 1
#define _FILE_OFFSET_BITS 64

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

enum { RATE = 48000, FRAMES = RATE * 460 / 1000, LEAD = RATE / 100 };
static pthread_once_t pcm_once = PTHREAD_ONCE_INIT;
static int16_t pcm[FRAMES][2];
static int invalid;
_Static_assert(sizeof pcm == 88320, "460 ms stereo S16LE");

static double ramp(double t, double duration)
{
    return t >= duration ? 1.0 : 0.5 * (1.0 - cos(M_PI * t / duration));
}

static void synthesize(void)
{
    double mix[FRAMES];
    double peak = 0;
    for (int i = 0; i < FRAMES; ++i) {
        double t = (double)i / RATE;
        double value = 0;
        if (i >= LEAD && i < RATE * 210 / 1000) {
            double dt = t - 0.010, phase = 2 * M_PI * dt;
            double env = ramp(dt, 0.004) * exp(-dt / 0.085) * ramp(0.210 - t, 0.006);
            value = env * (sin(698.46 * phase) + 0.28 * sin(1396.92 * phase)
                         + 0.07 * sin(2095.38 * phase));
        }
        if (i >= RATE * 115 / 1000 && i < RATE * 450 / 1000) {
            double dt = t - 0.115, phase = 2 * M_PI * dt;
            double env = ramp(dt, 0.004) * exp(-dt / 0.125) * ramp(0.450 - t, 0.015);
            value += env * (sin(1046.50 * phase) + 0.12 * sin(1567.98 * phase)
                          + 0.22 * sin(2093.00 * phase));
        }
        if (!isfinite(value)) {
            ++invalid;
            value = 0;
        }
        mix[i] = value;
        if (fabs(value) > peak)
            peak = fabs(value);
    }
    double gain = peak > 0 ? 0.31 * 32767.0 / peak : 0;
    for (int i = 0; i < FRAMES; ++i) {
        double sample = mix[i] * gain;
        if (fabs(sample) > 32767.0) {
            ++invalid;
            sample = copysign(32767.0, sample);
        }
        pcm[i][0] = pcm[i][1] = (int16_t)lround(sample);
    }
}

int32_t omarchy_os_chime_synthesize_stats(int32_t *out, size_t len)
{
    if (!out || len < 5)
        return -EINVAL;
    pthread_once(&pcm_once, synthesize);
    out[0] = FRAMES;
    out[1] = out[2] = out[3] = 0;
    out[4] = invalid;
    for (int i = 0; i < FRAMES; ++i) {
        if (pcm[i][0] != pcm[i][1])
            ++out[4];
        for (int ch = 0; ch < 2; ++ch) {
            int value = abs(pcm[i][ch]);
            if (value > 32767) ++out[4];
            if (i < LEAD && value > out[1]) out[1] = value;
            if (value > out[2]) out[2] = value;
            if (i >= FRAMES - 16 && value > out[3]) out[3] = value;
        }
    }
    return 0;
}

/* Read the physical switch directly, before the volume daemon settles. */
static pthread_mutex_t switch_lock = PTHREAD_MUTEX_INITIALIZER;
static int switch_override = -1, switch_fd = -1;
static uint64_t retry_at;

static int bit_set(const uint8_t *bits, unsigned code)
{
    return !!(bits[code / 8] & (1u << (code % 8)));
}

static int is_mute_switch(int fd)
{
    uint8_t types[EV_MAX / 8 + 1] = {0}, keys[KEY_MAX / 8 + 1] = {0};
    char name[256] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof types), types) < 0 || !bit_set(types, EV_KEY) ||
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 || !bit_set(keys, KEY_MUTE) ||
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name) < 0)
        return 0;
    if (!strcmp(name, "gpio-keys-switch") || !strcmp(name, "gpio-keys") ||
        !strcmp(name, "Apple SMC power/lid events"))
        return 1;
    return !bit_set(keys, KEY_A) && !bit_set(keys, KEY_SPACE) && !strcasestr(name, "keyboard")
        && (strcasestr(name, "switch") || strcasestr(name, "mute"));
}

static int find_switch(void)
{
    DIR *dir = opendir("/dev/input");
    if (!dir)
        return -1;
    int fd = -1;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strncmp(entry->d_name, "event", 5))
            continue;
        fd = openat(dirfd(dir), entry->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (is_mute_switch(fd))
            break;
        close(fd);
        fd = -1;
    }
    closedir(dir);
    return fd;
}

static int read_switch(void)
{
    if (switch_override >= 0)
        return switch_override;
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    if (now < retry_at)
        return 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (switch_fd < 0)
            switch_fd = find_switch();
        if (switch_fd < 0)
            break;
        uint8_t bits[KEY_MAX / 8 + 1] = {0};
        if (ioctl(switch_fd, EVIOCGKEY(sizeof bits), bits) >= 0)
            return bit_set(bits, KEY_MUTE);
        close(switch_fd);
        switch_fd = -1;
    }
    retry_at = now + 5000;
    return 0;
}

int32_t omarchy_os_mute_switch_active(void)
{
    pthread_mutex_lock(&switch_lock);
    int active = read_switch();
    pthread_mutex_unlock(&switch_lock);
    return active;
}

void omarchy_os_mute_switch_set_override(int32_t mode)
{
    pthread_mutex_lock(&switch_lock);
    switch_override = mode;
    pthread_mutex_unlock(&switch_lock);
}

/* Only the worker and the synchronous CLI use the blocking Pulse Simple API. */
typedef struct pa_simple pa_simple;
typedef struct { uint32_t format, rate; uint8_t channels; } pa_sample_spec;
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } pa_buffer_attr;
enum { PA_SAMPLE_S16LE = 3, PA_STREAM_PLAYBACK = 1 };
static pthread_mutex_t playback_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    void *lib;
    pa_simple *(*create)(const char *, const char *, int, const char *, const char *,
                         const pa_sample_spec *, const void *, const pa_buffer_attr *, int *);
    int (*write)(pa_simple *, const void *, size_t, int *);
    int (*drain)(pa_simple *, int *);
    void (*free)(pa_simple *);
} pulse;

static int load_pulse(void)
{
    if (pulse.lib)
        return 0;
    void *lib = dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!lib)
        return -ENOENT;
    pulse.create = dlsym(lib, "pa_simple_new");
    pulse.write = dlsym(lib, "pa_simple_write");
    pulse.drain = dlsym(lib, "pa_simple_drain");
    pulse.free = dlsym(lib, "pa_simple_free");
    if (!pulse.create || !pulse.write || !pulse.drain || !pulse.free) {
        dlclose(lib);
        return -ENOSYS;
    }
    pulse.lib = lib;
    return 0;
}

static int play_once(void)
{
    int result = load_pulse();
    if (result < 0)
        return result;
    pthread_once(&pcm_once, synthesize);
    const pa_sample_spec spec = {PA_SAMPLE_S16LE, RATE, 2};
    const pa_buffer_attr attr = {UINT32_MAX, RATE * 2u * 2u / 25u, UINT32_MAX, UINT32_MAX, UINT32_MAX};
    int error = 0;
    pa_simple *stream = pulse.create(NULL, "omarchy-shell", PA_STREAM_PLAYBACK, NULL,
                                     "Power connected", &spec, NULL, &attr, &error);
    if (!stream)
        return error > 0 ? -error : -EIO;
    if (pulse.write(stream, pcm, sizeof pcm, &error) < 0 || pulse.drain(stream, &error) < 0)
        result = error > 0 ? -error : -EIO;
    pulse.free(stream);
    return result;
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static int started, stopping, pending, no_audio;
static uint32_t triggers;

void omarchy_os_chime_set_no_audio(int32_t disabled)
{
    pthread_mutex_lock(&lock);
    no_audio = disabled;
    if (disabled)
        pending = 0;
    pthread_mutex_unlock(&lock);
}

uint32_t omarchy_os_chime_test_count(void)
{
    pthread_mutex_lock(&lock);
    uint32_t count = triggers;
    pthread_mutex_unlock(&lock);
    return count;
}

void omarchy_os_chime_reset_test_count(void)
{
    pthread_mutex_lock(&lock);
    triggers = 0;
    pthread_mutex_unlock(&lock);
}

static int disabled(void)
{
    const char *env = getenv("OMARCHY_SHELL_NO_AUDIO");
    return stopping || no_audio || (env && *env && strcmp(env, "0"));
}

int32_t omarchy_os_chime_play_sync(void)
{
    pthread_mutex_lock(&playback_lock);
    pthread_mutex_lock(&lock);
    int skip = disabled();
    pthread_mutex_unlock(&lock);
    int result = skip ? -ECANCELED : play_once();
    pthread_mutex_unlock(&playback_lock);
    return result;
}

static void *chime_worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!pending && !stopping)
            pthread_cond_wait(&ready, &lock);
        if (stopping)
            break;
        pending = 0;
        pthread_mutex_unlock(&lock);
        omarchy_os_chime_play_sync();
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

void omarchy_os_play_charge_chime(void)
{
    pthread_mutex_lock(&lock);
    ++triggers;
    if (!disabled()) {
        if (!started)
            started = pthread_create(&worker, NULL, chime_worker, NULL) == 0;
        if (started) {
            pending = 1;
            pthread_cond_signal(&ready);
        }
    }
    pthread_mutex_unlock(&lock);
}

void omarchy_os_chime_shutdown(void)
{
    pthread_mutex_lock(&lock);
    if (stopping) {
        pthread_mutex_unlock(&lock);
        return;
    }
    stopping = 1;
    pending = 0;
    int join = started;
    pthread_cond_signal(&ready);
    pthread_mutex_unlock(&lock);
    if (join)
        pthread_join(worker, NULL);
    pthread_mutex_lock(&playback_lock);
    if (pulse.lib) {
        dlclose(pulse.lib);
        pulse.lib = NULL;
    }
    pthread_mutex_unlock(&playback_lock);
    pthread_mutex_lock(&switch_lock);
    if (switch_fd >= 0)
        close(switch_fd);
    switch_fd = -1;
    retry_at = 0;
    pthread_mutex_unlock(&switch_lock);
    pthread_mutex_lock(&lock);
    started = stopping = 0;
    pthread_mutex_unlock(&lock);
}

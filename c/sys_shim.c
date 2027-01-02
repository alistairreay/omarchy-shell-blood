#define _GNU_SOURCE 1
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#include <stdint.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sys/random.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/eventfd.h>
#include <utime.h>
#include <sys/inotify.h>
#include <sys/syscall.h>
#include <linux/memfd.h>

typedef struct pollfd OsPollFd;
typedef struct { int32_t hour, min, wday, mon, mday, sec, year; } OsLocalTime;
_Static_assert(sizeof(OsPollFd) == 8 && offsetof(OsPollFd, fd) == 0 &&
               offsetof(OsPollFd, events) == 4 && offsetof(OsPollFd, revents) == 6,
               "Linux pollfd ABI");
_Static_assert(sizeof(OsLocalTime) == 28 && sizeof(int) == 4, "Blood OS ABI");

static volatile sig_atomic_t wake_fd = -1;
static volatile sig_atomic_t stopping;

void omarchy_os_wake_signal(void)
{
    int saved = errno;
    int fd = wake_fd;
    uint64_t one = 1;
    if (fd >= 0) {
        ssize_t rc;
        do {
            rc = write(fd, &one, sizeof(one));
        } while (rc < 0 && errno == EINTR);
        // EAGAIN means the counter is already readable.
    }
    errno = saved;
}

static void stop_handler(int signo)
{
    int saved = errno;
    (void)signo;
    stopping = 1;
    omarchy_os_wake_signal();
    errno = saved;
}

static volatile sig_atomic_t reload_requested;
static volatile sig_atomic_t child_exited;
_Static_assert(__atomic_always_lock_free(sizeof(sig_atomic_t), 0), "signal-safe reload flag");

static void reload_handler(int signo)
{
    (void)signo;
    __atomic_store_n(&reload_requested, 1, __ATOMIC_RELAXED);
    omarchy_os_wake_signal();
}

static void child_handler(int signo)
{
    (void)signo;
    __atomic_store_n(&child_exited, 1, __ATOMIC_RELAXED);
    omarchy_os_wake_signal();
}

int32_t omarchy_os_take_child_signal(void)
{
    return __atomic_exchange_n(&child_exited, 0, __ATOMIC_RELAXED);
}

int32_t omarchy_os_take_reload_signal(void)
{
    return __atomic_exchange_n(&reload_requested, 0, __ATOMIC_RELAXED);
}

int32_t omarchy_os_raise_usr1(void) { return raise(SIGUSR1); }

int32_t omarchy_os_install_signals(void)
{
    if (wake_fd >= 0) return wake_fd;
    int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (fd < 0) return -errno;
    const int signals[] = { SIGTERM, SIGINT, SIGUSR1, SIGCHLD };
    struct sigaction action = {0}, previous[4];
    sigemptyset(&action.sa_mask);
    stopping = 0;
    wake_fd = fd;
    for (int i = 0; i < 4; ++i) {
        action.sa_handler = signals[i] == SIGCHLD ? child_handler :
                            signals[i] == SIGUSR1 ? reload_handler : stop_handler;
        action.sa_flags = signals[i] == SIGCHLD ? SA_NOCLDSTOP : 0;
        if (sigaction(signals[i], &action, &previous[i]) == 0) continue;
        int error = errno;
        while (i > 0) {
            --i;
            sigaction(signals[i], &previous[i], NULL);
        }
        wake_fd = -1;
        close(fd);
        return -error;
    }
    return fd;
}

int32_t omarchy_os_should_stop(void) { return stopping != 0; }

void omarchy_os_drain_eventfd(int32_t fd)
{
    if (fd < 0) return;
    // A non-semaphore eventfd read takes the entire accumulated count.
    uint64_t value;
    ssize_t rc;
    do {
        rc = read(fd, &value, sizeof(value));
    } while (rc < 0 && errno == EINTR);
}

int32_t omarchy_os_poll(OsPollFd *fds, size_t len, int32_t nfds, int32_t timeout_ms)
{
    if (nfds < 0 || (size_t)nfds > len || (nfds && !fds)) return -EINVAL;
    int rc = poll(fds, (nfds_t)nfds, timeout_ms);
    return rc < 0 ? -errno : rc;
}

uint64_t omarchy_os_wall_seconds(void)
{
    time_t now = time(NULL);
    return now > 0 ? (uint64_t)now : 0;
}

static pthread_mutex_t localtime_mu = PTHREAD_MUTEX_INITIALIZER;
static int64_t tz_mtime_sec = -1;
static int64_t tz_mtime_nsec = -1;
static int tz_initialized = 0;
static char tz_env_cached[128];
static int tz_env_set = 0;

int32_t omarchy_os_localtime(OsLocalTime *out)
{
    if (!out) return -EINVAL;
    pthread_mutex_lock(&localtime_mu);
    const char *tz_env = getenv("TZ");
    int env_changed = (tz_env != NULL) != tz_env_set ||
                      (tz_env && strncmp(tz_env, tz_env_cached, sizeof(tz_env_cached) - 1) != 0);
    struct stat st;
    int have_stat = stat("/etc/localtime", &st) == 0;
    int mtime_changed = have_stat && ((int64_t)st.st_mtim.tv_sec != tz_mtime_sec ||
                                      (int64_t)st.st_mtim.tv_nsec != tz_mtime_nsec);
    if (!tz_initialized || env_changed || mtime_changed) {
        tzset();
        tz_initialized = 1;
        if (have_stat) {
            tz_mtime_sec = (int64_t)st.st_mtim.tv_sec;
            tz_mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
        }
        if (tz_env) {
            strncpy(tz_env_cached, tz_env, sizeof(tz_env_cached) - 1);
            tz_env_cached[sizeof(tz_env_cached) - 1] = 0;
            tz_env_set = 1;
        } else {
            tz_env_cached[0] = 0;
            tz_env_set = 0;
        }
    }
    time_t now = time(NULL);
    struct tm tm;
    int ok = (now != (time_t)-1 && localtime_r(&now, &tm) != NULL);
    pthread_mutex_unlock(&localtime_mu);
    if (!ok) return -1;
    *out = (OsLocalTime){ tm.tm_hour, tm.tm_min, tm.tm_wday, tm.tm_mon, tm.tm_mday, tm.tm_sec, tm.tm_year + 1900 };
    return 0;
}

void omarchy_os_keyboard_notify(const uint8_t *path, size_t n, const uint8_t *data, size_t len)
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (!n || n >= sizeof(addr.sun_path) || memchr(path, 0, n)) return;
    memcpy(addr.sun_path, path, n);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    (void)sendto(fd, data, len, MSG_NOSIGNAL, (struct sockaddr *)&addr, sizeof(addr));
    close(fd);
}

uint64_t omarchy_os_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return 0;
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

int32_t omarchy_os_getpid(void) { return (int32_t)getpid(); }

// Filesystem paths may be non-UTF-8. Reject embedded NULs instead of acting
// on a different, truncated path.
static char *path_string(const uint8_t *path, size_t len)
{
    if (!path || !len || len == SIZE_MAX || memchr(path, 0, len)) {
        errno = EINVAL;
        return NULL;
    }
    char *s = malloc(len + 1);
    if (s) {
        memcpy(s, path, len);
        s[len] = '\0';
    }
    return s;
}

int32_t omarchy_os_inotify_init(void)
{
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

int32_t omarchy_os_inotify_add_watch(int32_t fd, const uint8_t *path, size_t len, uint32_t mask)
{
    char *s = path_string(path, len);
    if (!s) return -errno;
    int wd = inotify_add_watch(fd, s, mask);
    int result = wd < 0 ? -errno : wd;
    free(s);
    return result;
}

int32_t omarchy_os_inotify_rm_watch(int32_t fd, int32_t wd)
{
    return inotify_rm_watch(fd, wd) < 0 ? -errno : 0;
}

int32_t omarchy_os_inotify_next(const uint8_t *buf, size_t len, uint32_t *pos,
                                int32_t *wd, uint32_t *mask, uint8_t *name, size_t cap)
{
    struct inotify_event ev;
    if (!buf || !pos || !wd || !mask || *pos > len || len - *pos < sizeof(ev)) return -1;
    memcpy(&ev, buf + *pos, sizeof(ev));
    size_t start = *pos + sizeof(ev);
    if (ev.len > len - start || start + ev.len > UINT32_MAX) return -1;
    size_t n = strnlen((const char *)buf + start, ev.len);
    if (n > cap || n > INT32_MAX || (n && !name)) return -1;
    if (n) memcpy(name, buf + start, n);
    *wd = ev.wd;
    *mask = ev.mask;
    *pos = start + ev.len;
    return (int32_t)n;
}

int32_t omarchy_os_memfd_create(const uint8_t *name, size_t len)
{
    char *s = path_string(name, len);
    if (!s) return -errno;
    int fd = syscall(SYS_memfd_create, s, MFD_CLOEXEC);
    free(s);
    if (fd >= 0) return fd;
    const char *dirs[] = { getenv("XDG_RUNTIME_DIR"), "/tmp" };
    for (int i = 0; i < 2; ++i) {
        char *path;
        if (!dirs[i] || !*dirs[i]) continue;
        if (asprintf(&path, "%s/.omarchy-XXXXXX", dirs[i]) < 0) return -ENOMEM;
        fd = mkostemp(path, O_CLOEXEC);
        if (fd >= 0 && unlink(path) < 0) {
            int err = errno;
            close(fd);
            fd = -1;
            errno = err;
        }
        int err = errno;
        free(path);
        if (fd >= 0) return fd;
        errno = err;
    }
    return -errno;
}

int32_t omarchy_os_lseek_start(int32_t fd) { return lseek(fd, 0, SEEK_SET) < 0 ? -errno : 0; }

static char *resolve(const uint8_t *path, size_t len)
{
    char *s = path_string(path, len);
    if (!s) return NULL;
    char *real = realpath(s, NULL);
    int err = errno;
    free(s);
    errno = err;
    return real;
}

int32_t omarchy_os_realpath(const uint8_t *path, size_t len, uint8_t *out, size_t cap)
{
    char *real = resolve(path, len);
    if (!real) return -errno;
    size_t n = strlen(real);
    int rc = !out || n > cap || n > INT32_MAX ? -ENAMETOOLONG : (int)n;
    if (rc >= 0) memcpy(out, real, n);
    free(real);
    return rc;
}

int32_t omarchy_os_symlink_atomic(const uint8_t *target, size_t tlen, const uint8_t *link, size_t llen)
{
    char *real = resolve(target, tlen);
    if (!real) return -errno;
    char *dest = path_string(link, llen);
    int rc = dest ? 0 : -errno;
    if (dest && strcmp(real, dest)) {
        char *pending;
        if (asprintf(&pending, "%s.%ld.pending", dest, (long)getpid()) < 0) rc = -ENOMEM;
        else {
            if (symlink(real, pending) < 0) rc = -errno;
            else if (rename(pending, dest) < 0) {
                rc = -errno;
                unlink(pending);
            }
            free(pending);
        }
    }
    free(dest);
    free(real);
    return rc;
}

static int follow_stat(const uint8_t *path, size_t len, struct stat *st)
{
    char *s = path_string(path, len);
    if (!s) return -errno;
    int rc = stat(s, st) < 0 ? -errno : 0;
    free(s);
    return rc;
}

int32_t omarchy_os_statvfs(const uint8_t *path, size_t len, uint64_t *total, uint64_t *avail)
{
    if (!path || !len || !total || !avail || memchr(path, 0, len)) return 0;
    char *name = strndup((const char *)path, len);
    if (!name) return 0;
    struct statvfs st;
    int rc = statvfs(name, &st);
    free(name);
    if (rc) return 0;
    *total = (uint64_t)st.f_blocks * st.f_frsize;
    *avail = (uint64_t)st.f_bavail * st.f_frsize;
    return 1;
}

int32_t omarchy_os_stat_mtime_size(const uint8_t *path, size_t len, int64_t *pair, size_t n)
{
    if (!pair || n < 2) return -EINVAL;
    struct stat st;
    int rc = follow_stat(path, len, &st);
    if (rc < 0) return rc;
    pair[0] = st.st_mtime;
    pair[1] = st.st_size;
    return 0;
}

int32_t omarchy_os_is_dir(const uint8_t *path, size_t len)
{
    struct stat st;
    return !follow_stat(path, len, &st) && S_ISDIR(st.st_mode);
}

int32_t omarchy_os_is_file(const uint8_t *path, size_t len)
{
    struct stat st;
    return !follow_stat(path, len, &st) && S_ISREG(st.st_mode);
}

int32_t omarchy_os_chmod(const uint8_t *path, size_t len, uint32_t mode)
{
    char *s = path_string(path, len);
    if (!s) return -errno;
    int result = chmod(s, (mode_t)mode) < 0 ? -errno : 0;
    free(s);
    return result;
}

int32_t omarchy_os_touch_mtime(const uint8_t *path, size_t len)
{
    char *s = path_string(path, len);
    if (!s) return -errno;
    const struct timespec times[2] = { { 0, UTIME_OMIT }, { 0, UTIME_NOW } };
    int result = utimensat(AT_FDCWD, s, times, 0) < 0 ? -errno : 0;
    free(s);
    return result;
}

static int path_stat(const uint8_t *path, size_t len, struct stat *st)
{
    char *s = path_string(path, len);
    if (!s) return 0;
    int ok = lstat(s, st) == 0;
    free(s);
    return ok;
}

uint64_t omarchy_os_path_inode(const uint8_t *path, size_t len)
{
    struct stat st;
    return path_stat(path, len, &st) ? (uint64_t)st.st_ino : 0;
}

int32_t omarchy_os_is_socket(const uint8_t *path, size_t len)
{
    struct stat st;
    return path_stat(path, len, &st) && S_ISSOCK(st.st_mode);
}

int32_t omarchy_os_unlink(const uint8_t *path, size_t len)
{
    char *s = path_string(path, len);
    if (!s) return -errno;
    int result = unlink(s) < 0 ? -errno : 0;
    free(s);
    return result;
}

int32_t omarchy_os_rename(const uint8_t *old_path, size_t old_len,
                          const uint8_t *new_path, size_t new_len)
{
    char *from = path_string(old_path, old_len);
    if (!from) return -errno;
    char *to = path_string(new_path, new_len);
    int result = !to || rename(from, to) < 0 ? -errno : 0;
    free(to);
    free(from);
    return result;
}

enum { SOCKET_FLAGS = SOCK_CLOEXEC | SOCK_NONBLOCK };

static int unix_address(struct sockaddr_un *addr, const uint8_t *path, size_t len)
{
    if (len >= sizeof(addr->sun_path)) return -ENAMETOOLONG;
    if (!path || !len || memchr(path, 0, len)) return -EINVAL;
    memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    memcpy(addr->sun_path, path, len);
    return (int)(offsetof(struct sockaddr_un, sun_path) + len + 1);
}

static int close_error(int fd)
{
    int error = errno;
    close(fd);
    return -error;
}

int32_t omarchy_os_unix_bind_listen(const uint8_t *path, size_t len, uint32_t mode)
{
    struct sockaddr_un addr;
    int size = unix_address(&addr, path, len);
    if (size < 0) return size;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCKET_FLAGS, 0);
    if (fd < 0) return -errno;
    if (bind(fd, (struct sockaddr *)&addr, (socklen_t)size) < 0) return close_error(fd);
    struct stat bound;
    if (lstat(addr.sun_path, &bound) < 0) return close_error(fd);
    if (!S_ISSOCK(bound.st_mode)) {
        close(fd);
        return -EEXIST;
    }
    if (chmod(addr.sun_path, (mode_t)mode) < 0 || listen(fd, 64) < 0) {
        int error = errno;
        struct stat current;
        if (lstat(addr.sun_path, &current) == 0 && current.st_dev == bound.st_dev &&
            current.st_ino == bound.st_ino) unlink(addr.sun_path);
        close(fd);
        return -error;
    }
    return fd;
}

int32_t omarchy_os_unix_connect(const uint8_t *path, size_t len)
{
    struct sockaddr_un addr;
    int size = unix_address(&addr, path, len);
    if (size < 0) return size;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCKET_FLAGS, 0);
    if (fd < 0) return -errno;
    if (connect(fd, (struct sockaddr *)&addr, (socklen_t)size) < 0 && errno != EINPROGRESS)
        return close_error(fd);
    return fd;
}

int32_t omarchy_os_unix_accept_nonblock(int32_t listen_fd)
{
    int fd;
    do {
        fd = accept4(listen_fd, NULL, NULL, SOCKET_FLAGS);
    } while (fd < 0 && errno == EINTR);
    return fd < 0 ? -errno : fd;
}

int32_t omarchy_os_unix_pair_nonblock(int32_t *out_fds, size_t len)
{
    if (!out_fds || len < 2) return -EINVAL;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCKET_FLAGS, 0, pair) < 0) return -errno;
    out_fds[0] = pair[0];
    out_fds[1] = pair[1];
    return 0;
}

int32_t omarchy_os_fd_read(int32_t fd, uint8_t *buf, size_t len)
{
    if (len && !buf) return -EINVAL;
    if (len > INT32_MAX) len = INT32_MAX;
    ssize_t n = read(fd, buf, len);
    return n < 0 ? -errno : (int32_t)n;
}

int32_t omarchy_os_fd_write(int32_t fd, const uint8_t *buf, size_t len)
{
    if (len && !buf) return -EINVAL;
    if (len > INT32_MAX) len = INT32_MAX;
    ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
    if (n < 0 && errno == ENOTSOCK) n = write(fd, buf, len);
    return n < 0 ? -errno : (int32_t)n;
}

void omarchy_os_fd_close(int32_t fd)
{
    if (fd < 0) return;
    if (wake_fd == fd) wake_fd = -1;
    close(fd);
}

// The hardware worker serializes spawning, checking and reaping. Keep all
// allocation, environment construction and PATH lookup preparation before fork.
static char **unpack_argv(const uint8_t *packed, size_t len, int32_t argc)
{
    if (!packed || !len || len == SIZE_MAX || !packed[0] || argc < 1 || (size_t)argc > len)
        return NULL;
    char **argv = calloc((size_t)argc + 1, sizeof(*argv));
    if (!argv) return NULL;
    char *storage = malloc(len + 1);
    if (!storage) {
        free(argv);
        return NULL;
    }
    memcpy(storage, packed, len);
    storage[len] = '\0';
    size_t pos = 0;
    for (int32_t i = 0; i < argc; ++i) {
        if (pos >= len) goto invalid;
        argv[i] = storage + pos;
        pos += strlen(argv[i]) + 1;
    }
    // Allow a missing final terminator, but never ignore extra arguments.
    if (pos >= len) return argv;
invalid:
    free(storage);
    free(argv);
    return NULL;
}

static void free_argv(char **argv)
{
    free(argv[0]);
    free(argv);
}

static char **command_environment(char *const inherited[])
{
    size_t count = 0;
    while (inherited[count]) ++count;
    char **env = calloc(count + 2, sizeof(*env));
    if (!env) return NULL;
    size_t n = 0;
    env[n++] = "LC_ALL=C.UTF-8";
    for (size_t i = 0; i < count; ++i)
        if (strncmp(inherited[i], "LC_ALL=", 7) != 0) env[n++] = inherited[i];
    return env;
}

// Never let a pipe endpoint alias a stdio destination, even when the parent
// was launched with one or more of the standard descriptors already closed.
static int above_stdio(int fd)
{
    if (fd < 0 || fd > STDERR_FILENO) return fd;
    int copy = fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    int saved = errno;
    close(fd);
    errno = saved;
    return copy;
}

static int make_pipe(int ends[2])
{
    if (pipe2(ends, O_CLOEXEC) < 0) return -errno;
    for (int i = 0; i < 2; ++i) {
        ends[i] = above_stdio(ends[i]);
        if (ends[i] < 0) return close_error(ends[1 - i]);
    }
    return 0;
}

static pid_t wait_for(pid_t pid, int *status, int options)
{
    pid_t rc;
    do {
        rc = waitpid(pid, status, options);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static int exec_child(char *const argv[], char *const env[], const char *path, char *candidate)
{
    if (!path) {
        execve(argv[0], argv, env);
        return errno;
    }
    // Search after chdir so relative PATH entries refer to the requested cwd.
    size_t name_len = strlen(argv[0]);
    int error = ENOENT;
    for (;;) {
        const char *end = strchr(path, ':');
        size_t n = end ? (size_t)(end - path) : strlen(path);
        if (n) {
            memcpy(candidate, path, n);
            candidate[n++] = '/';
        }
        memcpy(candidate + n, argv[0], name_len + 1);
        execve(candidate, argv, env);
        if (errno == EACCES) error = EACCES;
        else if (errno != ENOENT && errno != ENOTDIR) return errno;
        if (!end) return error;
        path = end + 1;
    }
}

static char **override_environment(char *const inherited[], char *entry, size_t key_len)
{
    size_t count = 0;
    while (inherited[count]) ++count;
    char **env = calloc(count + 2, sizeof(*env));
    if (!env) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(inherited[i], entry, key_len + 1) != 0) env[n++] = inherited[i];
    }
    env[n++] = entry;
    return env;
}

static pid_t launch_with_env(char *const argv[], const char *cwd, int input, int output,
                             int timed, int merge, char *env_entry, size_t env_key_len)
{
    int ack[2] = { -1, -1 };
    int null_fd = -1;
    const char *path = NULL;
    char *candidate = NULL;
    char *empty[] = { NULL };
    char **env = environ ? environ : empty;
    int free_env = 0;
    if (timed) {
        env = command_environment(env);
        free_env = 1;
    } else if (env_entry) {
        env = override_environment(env, env_entry, env_key_len);
        free_env = 1;
    }
    if (!env) return -ENOMEM;
    pid_t pid = -ENOMEM;
    if (!strchr(argv[0], '/')) {
        path = getenv("PATH");
        if (!path) path = "/bin:/usr/bin";
        size_t n = strlen(path), m = strlen(argv[0]);
        if (m > SIZE_MAX - 2 || n > SIZE_MAX - 2 - m) goto done;
        candidate = malloc(n + m + 2);
        if (!candidate) goto done;
    }
    null_fd = above_stdio(open("/dev/null", O_RDWR | O_CLOEXEC));
    if (null_fd < 0) {
        pid = -errno;
        goto done;
    }
    // A timed command reports exec failure via its exit code. Never block
    // waiting for an exec handshake outside the timed poll loop.
    if (!timed) {
        pid = make_pipe(ack);
        if (pid < 0) goto done;
    }
    pid = fork();
    if (pid == 0) {
        if (!timed) close(ack[0]);
        int error;
        if ((timed ? setpgid(0, 0) : setsid()) < 0 ||
            (cwd && chdir(cwd) < 0) ||
            dup2(input >= 0 ? input : null_fd, STDIN_FILENO) < 0 ||
            dup2(output >= 0 ? output : null_fd, STDOUT_FILENO) < 0 ||
            dup2(merge ? output : null_fd, STDERR_FILENO) < 0) {
            error = errno;
        } else {
            error = exec_child(argv, env, path, candidate);
        }
        if (!timed) {
            ssize_t rc;
            do {
                rc = write(ack[1], &error, sizeof(error));
            } while (rc < 0 && errno == EINTR);
        }
        _exit(127);
    }
    if (pid < 0) pid = -errno;
    if (!timed) {
        close(ack[1]);
        if (pid > 0) {
            int error = 0;
            ssize_t n;
            do {
                n = read(ack[0], &error, sizeof(error));
            } while (n < 0 && errno == EINTR);
            // Successful exec closes the write end via O_CLOEXEC.
            if (n != 0) {
                if (n != (ssize_t)sizeof(error)) {
                    error = EIO;
                    kill(pid, SIGKILL);
                }
                wait_for(pid, NULL, 0);
                pid = -error;
            }
        }
        close(ack[0]);
    }
done:
    if (null_fd >= 0) close(null_fd);
    free(candidate);
    if (free_env) free(env);
    return pid;
}

static pid_t launch(char *const argv[], const char *cwd, int input, int output, int timed, int merge)
{
    return launch_with_env(argv, cwd, input, output, timed, merge, NULL, 0);
}

// Only detached applications belong to the hardware worker's reaper.
// waitpid(-1) could steal an in-flight wallpaper helper's exit status.
typedef struct Child { struct Child *next; pid_t pid; } Child;
static Child *detached;

int32_t omarchy_os_spawn_detached(const uint8_t *packed, size_t len, int32_t argc,
                                  const uint8_t *cwd, size_t cwd_len)
{
    char **argv = unpack_argv(packed, len, argc);
    if (!argv) return -EINVAL;
    char *dir = cwd_len ? path_string(cwd, cwd_len) : NULL;
    Child *app = malloc(sizeof(*app));
    pid_t pid = !app ? -ENOMEM : cwd_len && !dir ? -errno : launch(argv, dir, -1, -1, 0, 0);
    if (pid > 0) {
        *app = (Child){ detached, pid };
        detached = app;
    } else free(app);
    free(dir);
    free_argv(argv);
    return pid;
}

int32_t omarchy_os_spawn_bg(const uint8_t *packed, size_t len, int32_t argc)
{
    char **argv = unpack_argv(packed, len, argc);
    if (!argv) return -EINVAL;
    pid_t pid = launch(argv, NULL, -1, -1, 0, 0);
    free_argv(argv);
    return pid;
}

void omarchy_os_kill_wait(int32_t pid)
{
    if (pid <= 1) return;
    // Keep the leader unreaped until the group is stopped, preventing PID reuse.
    siginfo_t info = {0};
    while (waitid(P_PID, pid, &info, WEXITED | WNOHANG | WNOWAIT) < 0)
        if (errno != EINTR) return;
    kill(-pid, SIGTERM);
    kill(pid, SIGTERM);
    if (!info.si_pid) poll(NULL, 0, 100);
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    wait_for(pid, NULL, 0);
}

// Only Today threads opt into cancellation. Invalidate in-flight work on
// hide, reconfiguration or shutdown without blocking the compositor thread.
static _Atomic uint32_t today_epoch;
static _Thread_local uint32_t today_job;

void omarchy_os_today_epoch(uint32_t epoch)
{
    atomic_store(&today_epoch, epoch);
}

int32_t omarchy_os_today_current(uint32_t epoch)
{
    today_job = epoch;
    return epoch != 0 && epoch == atomic_load(&today_epoch);
}

static int capture_output(pid_t pid, int fd, uint64_t deadline, uint8_t *out, size_t capacity,
                          int32_t *exit_code)
{
    size_t used = 0;
    int eof = 0;
    int error = ETIMEDOUT;
    for (;;) {
        if (today_job && today_job != atomic_load(&today_epoch)) {
            error = ECANCELED;
            break;
        }
        if (eof) {
            int status;
            pid_t done = wait_for(pid, &status, WNOHANG);
            if (done == pid) {
                int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
                if (exit_code) *exit_code = code;
                return exit_code || !code ? (int)used : -EIO;
            }
            if (done < 0) return -errno;
        }
        uint64_t now = omarchy_os_monotonic_ms();
        if (now >= deadline) break;
        uint64_t left = deadline - now;
        int timeout = left > INT32_MAX ? INT32_MAX : (int)left;
        // A process can close stdout long before it exits. Continue to
        // enforce the deadline without spinning on POLLHUP.
        if (today_job && timeout > 50) timeout = 50;
        if (eof && timeout > 10) timeout = 10;
        struct pollfd pfd = { .fd = eof ? -1 : fd, .events = POLLIN };
        int ready = poll(&pfd, 1, timeout);
        if (ready < 0) {
            if (errno == EINTR) continue;
            error = errno;
            break;
        }
        if (!ready) continue;
        if (pfd.revents & POLLNVAL) {
            error = EBADF;
            break;
        }
        // Keep draining past the caller's buffer limit so the child can
        // finish. Check time between reads even for continuously full pipes.
        uint8_t discard[4096];
        size_t space = capacity - used;
        ssize_t n = space ? read(fd, out + used, space) : read(fd, discard, sizeof(discard));
        if (n > 0) {
            if (space) used += (size_t)n;
        } else if (n == 0) {
            eof = 1;
        } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
            error = errno;
            break;
        }
    }
    // Keep the group leader unreaped until EOF so descendants holding the
    // pipe open can also be stopped. The direct kill covers pre-setpgid failure.
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    wait_for(pid, NULL, 0);
    return -error;
}

static int run_cmd(const uint8_t *packed, size_t len, int32_t argc,
                   int32_t timeout_sec, uint8_t *out, size_t capacity, int32_t *exit_code)
{
    if (today_job && today_job != atomic_load(&today_epoch)) return -ECANCELED;
    if (timeout_sec <= 0 || (capacity && !out)) return -EINVAL;
    if (capacity > INT32_MAX) capacity = INT32_MAX;
    uint64_t deadline = omarchy_os_monotonic_ms() + (uint64_t)timeout_sec * 1000;
    char **argv = unpack_argv(packed, len, argc);
    if (!argv) return -EINVAL;
    int ends[2];
    int rc = make_pipe(ends);
    if (rc < 0) {
        free_argv(argv);
        return rc;
    }
    int flags = fcntl(ends[0], F_GETFL);
    if (flags < 0 || fcntl(ends[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        rc = -errno;
    } else {
        rc = launch(argv, NULL, -1, ends[1], 1, exit_code != NULL);
    }
    free_argv(argv);
    close(ends[1]);
    if (rc > 0) rc = capture_output(rc, ends[0], deadline, out, capacity, exit_code);
    close(ends[0]);
    return rc;
}

int32_t omarchy_os_run_cmd_timeout(const uint8_t *packed, size_t len, int32_t argc,
                                  int32_t timeout_sec, uint8_t *out, size_t capacity)
{
    return run_cmd(packed, len, argc, timeout_sec, out, capacity, NULL);
}

int32_t omarchy_os_run_cmd_capture_any(const uint8_t *packed, size_t len, int32_t argc,
                                      int32_t timeout_sec, uint8_t *out, size_t capacity,
                                      int32_t *exit_code)
{
    if (!exit_code) return -EINVAL;
    *exit_code = -1;
    return run_cmd(packed, len, argc, timeout_sec, out, capacity, exit_code);
}

void omarchy_os_reap_children(void)
{
    Child **link = &detached;
    while (*link) {
        Child *app = *link;
        if (wait_for(app->pid, NULL, WNOHANG) == 0) link = &app->next;
        else {
            *link = app->next;
            free(app);
        }
    }
}

int32_t omarchy_os_child_alive(int32_t pid)
{
    return pid > 0 && wait_for(pid, NULL, WNOHANG) == 0;
}

int32_t omarchy_os_powerd_send(const uint8_t *cmd, size_t len)
{
    if (!cmd || len == 0 || len > 120) return -EINVAL;
    const char *sock_path = getenv("OMARCHY_POWERD_SOCK");
    if (!sock_path || !*sock_path) sock_path = "/run/omarchy-powerd.sock";
    struct sockaddr_un addr;
    int size = unix_address(&addr, (const uint8_t *)sock_path, strlen(sock_path));
    if (size < 0) return size;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -errno;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, (struct sockaddr *)&addr, (socklen_t)size) < 0)
        return close_error(fd);
    char buf[128];
    memcpy(buf, cmd, len);
    size_t total = len;
    if (buf[total - 1] != '\n') buf[total++] = '\n';
    size_t sent = 0;
    while (sent < total) {
        ssize_t n = send(fd, buf + sent, total - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return close_error(fd);
        }
        if (n == 0) return close_error(fd);
        sent += (size_t)n;
    }
    char reply[64];
    ssize_t rn;
    do {
        rn = recv(fd, reply, sizeof(reply) - 1, 0);
    } while (rn < 0 && errno == EINTR);
    int err = (rn < 0) ? -errno : 0;
    close(fd);
    if (rn < 0) return err;
    reply[rn] = '\0';
    return strncmp(reply, "ok", 2) == 0 ? 0 : -EIO;
}

static const char *const INHIBIT_WHAT = "--what=idle";

int32_t omarchy_os_inhibit_what(uint8_t *out, size_t len)
{
    size_t n = strlen(INHIBIT_WHAT);
    if (!out || len < n) return -EINVAL;
    memcpy(out, INHIBIT_WHAT, n);
    return (int32_t)n;
}

int32_t omarchy_os_inhibit_start(int32_t *pair, size_t len)
{
    if (!pair || len < 2) return -EINVAL;
    char *argv[] = { "systemd-inhibit", (char *)INHIBIT_WHAT, "--mode=block",
                     "--why=Omarchy Stay Awake", "cat", NULL };
    int ends[2];
    int rc = make_pipe(ends);
    if (rc < 0) return rc;
    pid_t pid = launch(argv, NULL, ends[0], -1, 0, 0);
    close(ends[0]);
    if (pid < 0) {
        close(ends[1]);
        return pid;
    }
    pair[0] = pid;
    pair[1] = ends[1];
    return 0;
}

void omarchy_os_inhibit_stop(int32_t pid, int32_t write_fd)
{
    omarchy_os_fd_close(write_fd);
    if (pid <= 0) return;
    // Give cat time to see EOF and systemd-inhibit time to release the lock.
    for (int i = 0; i < 25; ++i) {
        if (!omarchy_os_child_alive(pid)) return;
        poll(NULL, 0, 10);
    }
    if (omarchy_os_child_alive(pid)) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        wait_for(pid, NULL, 0);
    }
}


// Keep the original descriptor until cleanup, even if activation times out.
int32_t omarchy_os_secret_mode(int32_t fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 ? (int32_t)(st.st_mode & 0777) : -errno;
}

int32_t omarchy_os_erase_unlink(int32_t fd, const uint8_t *path, size_t len)
{
    char name[96];
    if (fd < 0 || !path || !len || len >= sizeof name) return -EINVAL;
    memcpy(name, path, len);
    name[len] = 0;
    const char zeros[256] = {0};
    off_t size = lseek(fd, 0, SEEK_END);
    int rc = size < 0 ? -errno : 0;
    for (off_t pos = 0; pos < size;) {
        ssize_t n = pwrite(fd, zeros, size-pos > 256 ? 256 : size-pos, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { rc = -EIO; break; }
        pos += n;
    }
    while (fsync(fd) < 0) {
        if (errno != EINTR) { rc = -errno; break; }
    }
    if (unlink(name) < 0) rc = -errno;
    close(fd);
    return rc;
}

int32_t omarchy_os_write_secret_file(const uint8_t *secret, size_t n, uint8_t *path, size_t len)
{
    uint64_t nonce;
    if (!path || len < 48 || !secret || !n || n > 512 || memchr(secret, 0, n)) return -EINVAL;
    if (getrandom(&nonce, sizeof nonce, 0) != sizeof nonce) return -EIO;
    int size = snprintf((char *)path, len, "/tmp/omarchy-wifi-%016llx", (unsigned long long)nonce);
    int fd = open((char *)path, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -errno;
    char buf[576] = "802-11-wireless-security.psk:";
    size_t used = strlen(buf);
    for (size_t i = 0; i < n; ++i)
        if (secret[i] != '\n' && secret[i] != '\r') buf[used++] = secret[i];
    buf[used++] = '\n';
    int ok = fchmod(fd, 0600) == 0 && write(fd, buf, used) == (ssize_t)used;
    explicit_bzero(buf, sizeof buf);
    if (ok) return fd;
    omarchy_os_erase_unlink(fd, path, size);
    return -EIO;
}

int32_t omarchy_os_stream_open(const uint8_t *packed, size_t len, int32_t argc,
                               int32_t *pair, size_t count)
{
    if (!pair || count < 2) return -EINVAL;
    char **argv = unpack_argv(packed, len, argc);
    if (!argv) return -EINVAL;
    int ends[2];
    int rc = make_pipe(ends);
    if (rc < 0) { free_argv(argv); return rc; }
    pid_t pid = launch(argv, NULL, ends[0], -1, 0, 0);
    free_argv(argv);
    close(ends[0]);
    if (pid < 0) { close(ends[1]); return pid; }
    if (fcntl(ends[1], F_SETFL, O_NONBLOCK) < 0) {
        omarchy_os_inhibit_stop(pid, ends[1]);
        return -EIO;
    }
    pair[0] = pid;
    pair[1] = ends[1];
    return 0;
}

int32_t omarchy_os_stream_write(int32_t fd, const uint8_t *data, size_t len)
{
    // Ignore SIGPIPE for this write only. Do not change signal handling in launched apps.
    sigset_t mask, old, pending;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    int status = pthread_sigmask(SIG_BLOCK, &mask, &old);
    if (status) return -status;
    sigpending(&pending);
    ssize_t n;
    do { n = write(fd, data, len); } while (n < 0 && errno == EINTR);
    int rc = n < 0 ? -errno : (size_t)n == len ? 0 : -EIO;
    if (rc == -EPIPE && !sigismember(&pending, SIGPIPE)) {
        while (sigtimedwait(&mask, NULL, &(struct timespec){0}) < 0 && errno == EINTR) {}
    }
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return rc;
}

void omarchy_os_stream_close(int32_t pid, int32_t fd)
{
    omarchy_os_inhibit_stop(pid, fd);
}

int32_t omarchy_os_pid(void)
{
    return (int32_t)getpid();
}

int32_t omarchy_os_is_executable(const uint8_t *path, size_t len)
{
    char *s = path_string(path, len);
    if (!s) return 0;
    struct stat st;
    int ok = stat(s, &st) == 0 && S_ISREG(st.st_mode) && access(s, X_OK) == 0;
    free(s);
    return ok ? 1 : 0;
}

int32_t omarchy_os_spawn_pipe(const uint8_t *packed, size_t len, int32_t argc,
                              const uint8_t *env_key, size_t key_len,
                              const uint8_t *env_val, size_t val_len,
                              int32_t capture_stdout, int32_t *pair, size_t pair_len)
{
    if (!pair || pair_len < 2) return -EINVAL;
    pair[0] = -1;
    pair[1] = -1;
    char **argv = unpack_argv(packed, len, argc);
    if (!argv) return -EINVAL;
    char *env_entry = NULL;
    if (key_len > 0) {
        if (!env_key || memchr(env_key, 0, key_len) || memchr(env_key, '=', key_len) ||
            (val_len > 0 && (!env_val || memchr(env_val, 0, val_len))) ||
            key_len > SIZE_MAX - 2 || val_len > SIZE_MAX - 2 - key_len) {
            free_argv(argv);
            return -EINVAL;
        }
        env_entry = malloc(key_len + val_len + 2);
        if (!env_entry) {
            free_argv(argv);
            return -ENOMEM;
        }
        memcpy(env_entry, env_key, key_len);
        env_entry[key_len] = '=';
        if (val_len > 0) memcpy(env_entry + key_len + 1, env_val, val_len);
        env_entry[key_len + 1 + val_len] = '\0';
    }
    int ends[2] = { -1, -1 };
    if (capture_stdout) {
        int rc = make_pipe(ends);
        if (rc < 0) {
            free(env_entry);
            free_argv(argv);
            return rc;
        }
        int flags = fcntl(ends[0], F_GETFL);
        if (flags < 0 || fcntl(ends[0], F_SETFL, flags | O_NONBLOCK) < 0) {
            int err = errno;
            close(ends[0]);
            close(ends[1]);
            free(env_entry);
            free_argv(argv);
            return -err;
        }
    }
    pid_t pid = launch_with_env(argv, NULL, -1, capture_stdout ? ends[1] : -1, 0, 0, env_entry, key_len);
    free(env_entry);
    free_argv(argv);
    if (capture_stdout) close(ends[1]);
    if (pid < 0) {
        if (capture_stdout) close(ends[0]);
        return pid;
    }
    pair[0] = (int32_t)pid;
    pair[1] = capture_stdout ? (int32_t)ends[0] : -1;
    return 0;
}

int32_t omarchy_os_child_signal(int32_t pid, int32_t signo)
{
    if (pid <= 1) return -EINVAL;
    int sig;
    if (signo == 2) sig = SIGINT;
    else if (signo == 9) sig = SIGKILL;
    else if (signo == 15) sig = SIGTERM;
    else return -EINVAL;
    if (sig == SIGINT) {
        return kill((pid_t)pid, sig) < 0 ? -errno : 0;
    }
    int rc_pg = kill(-(pid_t)pid, sig);
    int rc_p = kill((pid_t)pid, sig);
    if (rc_pg < 0 && rc_p < 0) return -errno;
    return 0;
}

int32_t omarchy_os_child_try_wait(int32_t pid, int32_t *exit_code, size_t len)
{
    if (pid <= 1 || !exit_code || len < 1) return -EINVAL;
    int status = 0;
    pid_t rc = wait_for((pid_t)pid, &status, WNOHANG);
    if (rc == 0) return 0;
    if (rc == (pid_t)pid) {
        *exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        return 1;
    }
    return -errno;
}

int32_t omarchy_os_read_wav_tail(const uint8_t *path, size_t len, uint8_t *out, size_t cap)
{
    if (!out || cap < 2) return -EINVAL;
    if (cap > INT32_MAX) cap = INT32_MAX;
    char *s = path_string(path, len);
    if (!s) return -errno;
    int fd = open(s, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    free(s);
    if (fd < 0) return -errno;
    struct stat st;
    if (fstat(fd, &st) < 0) {
        int err = errno;
        close(fd);
        return -err;
    }
    if (st.st_size <= 44) {
        close(fd);
        return 0;
    }
    off_t pcm_bytes = (st.st_size - 44) & ~(off_t)1;
    size_t want = (uint64_t)pcm_bytes < (uint64_t)cap ? (size_t)pcm_bytes : cap;
    want &= ~(size_t)1;
    if (want == 0) {
        close(fd);
        return 0;
    }
    off_t offset = 44 + pcm_bytes - (off_t)want;
    ssize_t n;
    do {
        n = pread(fd, out, want, offset);
    } while (n < 0 && errno == EINTR);
    int err = errno;
    close(fd);
    return n < 0 ? -err : (int32_t)n;
}

// Native integration fixture. Always use a private session bus, even if the
// test runner inherited the address of a real desktop session.
static char *saved_session;
static pid_t fixture_pid;

void omarchy_os_test_bus_stop(void)
{
    if (!fixture_pid) return;
    if (saved_session) setenv("DBUS_SESSION_BUS_ADDRESS", saved_session, 1);
    else unsetenv("DBUS_SESSION_BUS_ADDRESS");
    free(saved_session);
    saved_session = NULL;
    kill(fixture_pid, SIGTERM);
    wait_for(fixture_pid, NULL, 0);
    fixture_pid = 0;
}

int32_t omarchy_os_test_bus_start(void)
{
    int ends[2];
    if (fixture_pid || make_pipe(ends) < 0) return 0;
    char *argv[] = { "dbus-daemon", "--session", "--nofork", "--print-address=1", NULL };
    pid_t child = launch(argv, NULL, -1, ends[1], 0, 0);
    close(ends[1]);
    if (child < 0) { close(ends[0]); return 0; }
    fixture_pid = child;
    const char *previous = getenv("DBUS_SESSION_BUS_ADDRESS");
    saved_session = previous ? strdup(previous) : NULL;
    char addr[512];
    struct pollfd p = { .fd = ends[0], .events = POLLIN };
    ssize_t n = poll(&p, 1, 3000) > 0 ? read(ends[0], addr, sizeof addr) : -1;
    close(ends[0]);
    if (n > 1 && addr[n-1] == '\n') {
        addr[n-1] = 0;
        if (!setenv("DBUS_SESSION_BUS_ADDRESS", addr, 1)) return 1;
    }
    omarchy_os_test_bus_stop();
    return 0;
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

int32_t omarchy_os_snapshot_wav(const uint8_t *src_path, size_t src_len,
                                const uint8_t *dst_path, size_t dst_len)
{
    char *src = path_string(src_path, src_len);
    if (!src) return -errno;
    char *dst = path_string(dst_path, dst_len);
    if (!dst) { free(src); return -errno; }
    int sfd = open(src, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    free(src);
    if (sfd < 0) { free(dst); return -errno; }
    struct stat st;
    if (fstat(sfd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 44) {
        close(sfd); free(dst); return 0;
    }
    /* Cap at 4 MiB (~2 min of 16 kHz mono s16le) */
    size_t want = (size_t)st.st_size;
    if (want > 4u * 1024u * 1024u) want = 4u * 1024u * 1024u;
    want &= ~(size_t)1;
    uint8_t *buf = malloc(want);
    if (!buf) { close(sfd); free(dst); return -ENOMEM; }
    size_t got = 0;
    while (got < want) {
        ssize_t n = read(sfd, buf + got, want - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(sfd);
    got &= ~(size_t)1;
    if (got <= 44 || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf); free(dst); return 0;
    }
    /* Patch RIFF total size and locate the 'data' chunk header to patch its size. */
    put_le32(buf + 4, (uint32_t)(got - 8));
    size_t off = 12;
    int patched = 0;
    while (off + 8 <= got && off < 512) {
        if (memcmp(buf + off, "data", 4) == 0) {
            put_le32(buf + off + 4, (uint32_t)(got - (off + 8)));
            patched = 1;
            break;
        }
        uint32_t csz = (uint32_t)buf[off + 4] | ((uint32_t)buf[off + 5] << 8)
                     | ((uint32_t)buf[off + 6] << 16) | ((uint32_t)buf[off + 7] << 24);
        if (csz > got || off + 8 + csz > got) break;
        off += 8 + csz + (csz & 1u);
    }
    if (!patched && got > 44) {
        put_le32(buf + 40, (uint32_t)(got - 44));
    }
    char tmp[4096];
    int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp)) {
        free(buf); free(dst); return -ENAMETOOLONG;
    }
    int dfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (dfd < 0) {
        int err = errno;
        free(buf); free(dst); return -err;
    }
    size_t pos = 0;
    int good = 1;
    while (pos < got) {
        ssize_t wr = write(dfd, buf + pos, got - pos);
        if (wr < 0 && errno == EINTR) continue;
        if (wr <= 0) { good = 0; break; }
        pos += (size_t)wr;
    }
    if (close(dfd) != 0) good = 0;
    free(buf);
    if (!good || rename(tmp, dst) != 0) {
        unlink(tmp);
        free(dst);
        return -EIO;
    }
    free(dst);
    return (int32_t)got;
}

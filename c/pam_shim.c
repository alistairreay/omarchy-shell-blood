#define _GNU_SOURCE 1
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <pwd.h>
#include <dlfcn.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>

// Linux-PAM application ABI. The runtime may be absent on minimal images.
typedef struct pam_handle pam_handle_t;
struct pam_message { int msg_style; const char *msg; };
struct pam_response { char *resp; int resp_retcode; };
struct pam_conv {
    int (*conv)(int, const struct pam_message **, struct pam_response **, void *);
    void *appdata_ptr;
};
enum { PAM_PROMPT_ECHO_OFF=1, PAM_PROMPT_ECHO_ON, PAM_ERROR_MSG, PAM_TEXT_INFO,
       PAM_CONV_ERR=19, PAM_DISALLOW_NULL_AUTHTOK=1 };
struct answers { const char *user; const uint8_t *secret; size_t len; };

void omarchy_os_erase(uint8_t *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static int converse(int n, const struct pam_message **msgs, struct pam_response **out, void *arg)
{
    struct answers *a = arg;
    if (n < 1 || n > 32 || !msgs || !out) return PAM_CONV_ERR;
    struct pam_response *r = calloc(n,sizeof(*r));
    if (!r) return PAM_CONV_ERR;
    for (int i = 0; i < n; ++i) {
        if (!msgs[i]) goto fail;
        switch (msgs[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF:
            r[i].resp = strndup((const char *)a->secret,a->len);
            break;
        case PAM_PROMPT_ECHO_ON:
            r[i].resp = strdup(a->user);
            break;
        case PAM_ERROR_MSG: case PAM_TEXT_INFO: continue;
        default: goto fail;
        }
        if (!r[i].resp) goto fail;
    }
    *out = r; // Ownership passes to the PAM module.
    return 0;
fail:
    for (int i = 0; i < n; ++i) {
        if (!r[i].resp) continue;
        omarchy_os_erase((uint8_t *)r[i].resp,strlen(r[i].resp));
        free(r[i].resp);
    }
    free(r);
    return PAM_CONV_ERR;
}

int32_t omarchy_os_current_user(uint8_t *out, size_t cap)
{
    struct passwd pwd, *found = NULL;
    char buf[16384];
    int rc = getpwuid_r(geteuid(),&pwd,buf,sizeof(buf),&found);
    const char *name = !rc && found ? found->pw_name : getenv("USER");
    if (!out || !name || !*name || strlen(name) > cap || strlen(name) > INT32_MAX) return -1;
    memcpy(out,name,strlen(name));
    return (int32_t)strlen(name);
}

int32_t omarchy_pam_authenticate(const uint8_t *service, size_t slen,
    const uint8_t *user, size_t ulen, const uint8_t *secret, size_t plen)
{
    if (!service || !user || !secret || !slen || !ulen || !plen ||
        slen > 255 || ulen > 1024 || plen > 4096 || memchr(service,0,slen) ||
        memchr(user,0,ulen) || memchr(secret,0,plen)) return -1;
    void *lib = dlopen("libpam.so.0",RTLD_NOW | RTLD_LOCAL);
    if (!lib) return -1;
    int (*start)(const char *, const char *, const struct pam_conv *, pam_handle_t **) = dlsym(lib,"pam_start");
    int (*auth)(pam_handle_t *,int) = dlsym(lib,"pam_authenticate");
    int (*account)(pam_handle_t *,int) = dlsym(lib,"pam_acct_mgmt");
    int (*end)(pam_handle_t *,int) = dlsym(lib,"pam_end");
    int result = -1;
    if (start && auth && account && end) {
        char svc[256], name[1025];
        memcpy(svc,service,slen);
        svc[slen] = 0;
        memcpy(name,user,ulen);
        name[ulen] = 0;
        struct answers a = {name,secret,plen};
        struct pam_conv conv = {converse,&a};
        pam_handle_t *handle = NULL;
        if (!start(svc,name,&conv,&handle) && handle) {
            int rc = auth(handle,PAM_DISALLOW_NULL_AUTHTOK);
            if (!rc) rc = account(handle,PAM_DISALLOW_NULL_AUTHTOK);
            int done = end(handle,rc);
            // Only infrastructure errors permit a helper retry. Account
            // expiry, unknown user, retry limits and denials are final.
            if (!rc) result = done ? -1 : 1;
            else if (rc > 5 && rc != 9 && rc != PAM_CONV_ERR) result = 0;
        }
    }
    dlclose(lib);
    return result;
}

// Execute the configured helper only on the worker. The six digits travel
// over a private stdin socket, never in argv, the environment or logs.
int32_t omarchy_pam_helper(const uint8_t *secret, size_t n)
{
    if (!secret || n != 6) return 0;
    char *cmd = getenv("OMARCHY_LOCK_PAM_CMD");
    char *path = "/usr/libexec/omarchy-lock-auth";
    char *direct[] = {path, NULL};
    char *custom[] = {"/bin/sh","-c",cmd,NULL};
    char **args = cmd && *cmd ? custom : direct;
    if (access(args[0],X_OK)) return -1;
    int fd[2];
    if (socketpair(AF_UNIX,SOCK_STREAM | SOCK_CLOEXEC,0,fd)) return -1;
    pid_t pid;
    posix_spawn_file_actions_t acts;
    posix_spawnattr_t attr;
    int rc = posix_spawn_file_actions_init(&acts);
    if (!rc) {
        int attr_rc = posix_spawnattr_init(&attr);
        if (attr_rc) {
            rc = attr_rc;
        } else {
            rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
            if (!rc) rc = posix_spawnattr_setpgroup(&attr, 0);
            if (!rc) rc = posix_spawn_file_actions_adddup2(&acts, fd[1], STDIN_FILENO);
            if (!rc) rc = posix_spawn_file_actions_addopen(&acts, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
            if (!rc) rc = posix_spawn_file_actions_addopen(&acts, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
            if (!rc) rc = posix_spawn(&pid, args[0], &acts, &attr, args, environ);
            posix_spawnattr_destroy(&attr);
        }
        posix_spawn_file_actions_destroy(&acts);
    }
    close(fd[1]);
    if (rc) { close(fd[0]); return -1; }
    int sent = send(fd[0],secret,n,MSG_NOSIGNAL) == (ssize_t)n &&
               send(fd[0],"\n",1,MSG_NOSIGNAL) == 1;
    close(fd[0]);
    int status;
    for (int i=0; i<1500; ++i) {
        pid_t child = waitpid(pid,&status,WNOHANG);
        if (child == pid) return sent && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (child < 0 && errno != EINTR) return -1;
        nanosleep(&(struct timespec){.tv_nsec=10000000},NULL);
    }
    kill(-pid,SIGKILL);
    while (waitpid(pid,&status,0) < 0 && errno == EINTR) {}
    return -1;
}

// Exercise the Linux conversation ABI without consulting a host PAM policy.
int32_t omarchy_pam_verify_conversation(void)
{
    uint8_t secret[6] = {'0','1','2','3','4','5'};
    struct answers a = {"fixture",secret,sizeof(secret)};
    struct pam_message m[] = {{PAM_PROMPT_ECHO_ON,"user"},{PAM_TEXT_INFO,"info"},
        {PAM_PROMPT_ECHO_OFF,"pin"},{PAM_ERROR_MSG,"message"}};
    const struct pam_message *msg[] = {m,m+1,m+2,m+3};
    struct pam_response *r = NULL;
    if (converse(4,msg,&r,&a) || !r) return 0;
    int ok = r[0].resp && !strcmp(r[0].resp,"fixture") && !r[1].resp &&
             r[2].resp && !strcmp(r[2].resp,"012345") && !r[3].resp;
    for (int i=0; i<4; ++i) {
        if (r[i].resp_retcode) ok = 0;
        if (r[i].resp) omarchy_os_erase((uint8_t *)r[i].resp,strlen(r[i].resp));
        free(r[i].resp);
    }
    free(r);
    r = NULL;
    m[3].msg_style = 99;
    ok = ok && converse(4,msg,&r,&a) == PAM_CONV_ERR && !r;
    omarchy_os_erase(secret,sizeof(secret));
    return ok && !memcmp(secret,(uint8_t[6]){0},6);
}

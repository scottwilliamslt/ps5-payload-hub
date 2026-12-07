#include "hub.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef HUB_HOST_TEST
typedef struct notify_request {
    char useless1[45];
    char message[3075];
} notify_request_t;

extern int sceKernelSendNotificationRequest(int device, notify_request_t *req,
                                            size_t size, int unused);
#endif

#define HUB_LOG_MAX_BYTES (256 * 1024)

static FILE *g_log_fp = NULL;
static int   g_notify_enabled = 1;

void hub_log_init(const char *log_path) {
    if (!log_path || !log_path[0]) return;

    struct stat st;
    if (stat(log_path, &st) == 0 && st.st_size > HUB_LOG_MAX_BYTES) {
        char backup[HUB_MAX_PATH];
        snprintf(backup, sizeof(backup), "%s.old", log_path);
        rename(log_path, backup);
    }

    g_log_fp = fopen(log_path, "a");
    if (g_log_fp) {
        setvbuf(g_log_fp, NULL, _IOLBF, 0);
    }
}

void hub_log_close(void) {
    if (g_log_fp) {
        fflush(g_log_fp);
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
}

void hub_log(const char *fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    time_t now = time(NULL);
    struct tm tm_now;
    char ts[32] = "00:00:00";
    if (localtime_r(&now, &tm_now)) {
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now);
    }

    if (g_log_fp) {
        fprintf(g_log_fp, "[%s] %s\n", ts, buf);
        fflush(g_log_fp);
    }
    fprintf(stderr, "[%s] [PS5Hub] %s\n", ts, buf);
}

void hub_notify_enable(int enabled) {
    g_notify_enabled = enabled ? 1 : 0;
}

void hub_notify(const char *fmt, ...) {
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    hub_log("[Notify] %s", msg);

#ifndef HUB_HOST_TEST
    if (!g_notify_enabled) return;
    notify_request_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.message, sizeof(req.message), "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
#else
    (void)g_notify_enabled;
#endif
}

int hub_mkdir_p(const char *dir) {
    if (!dir || !dir[0]) return -1;
    char tmp[HUB_MAX_PATH];
    size_t len = strlen(dir);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, dir, len + 1);

    if (len > 1 && tmp[len - 1] == '/') {
        tmp[len - 1] = '\0';
    }

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int hub_file_exists(const char *path) {
    struct stat st;
    return (path && stat(path, &st) == 0 && S_ISREG(st.st_mode));
}

int hub_copy_file_atomic(const char *src, const char *dst) {
    if (!src || !dst) return -1;

    char tmp[HUB_MAX_PATH];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;

    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) return -1;

    int out_fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out_fd < 0) {
        close(in_fd);
        return -1;
    }

    unsigned char buf[16384];
    ssize_t r;
    int err = 0;
    while ((r = read(in_fd, buf, sizeof(buf))) > 0) {
        ssize_t off = 0;
        while (off < r) {
            ssize_t w = write(out_fd, buf + off, (size_t)(r - off));
            if (w < 0) {
                if (errno == EINTR) continue;
                err = 1;
                break;
            }
            off += w;
        }
        if (err) break;
    }
    if (r < 0) err = 1;

    if (!err && fsync(out_fd) != 0) err = 1;
    close(in_fd);
    if (close(out_fd) != 0) err = 1;

    if (err) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, dst) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

void hub_sleep_ms(uint32_t ms) {
    if (ms == 0) return;
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000);
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {
        /* continue remaining sleep */
    }
}

/* Case-insensitive glob matcher supporting '*' and '?' */
static char ascii_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

int hub_wildcard_match(const char *pattern, const char *str) {
    if (!pattern || !str) return 0;
    const char *p = pattern;
    const char *s = str;
    const char *star = NULL;
    const char *match = NULL;

    while (*s) {
        if (*p == '*') {
            star = p++;
            match = s;
        } else if (*p == '?' || ascii_lower(*p) == ascii_lower(*s)) {
            p++;
            s++;
        } else if (star) {
            p = star + 1;
            s = ++match;
        } else {
            return 0;
        }
    }
    while (*p == '*') p++;
    return *p == '\0';
}

int hub_is_payload_filename(const char *name) {
    if (!name || !name[0] || name[0] == '.') return 0;
    if (strchr(name, '/') || strstr(name, "..")) return 0;
    const char *ext = strrchr(name, '.');
    if (!ext) return 0;
    return (strcasecmp(ext, ".elf") == 0 || strcasecmp(ext, ".bin") == 0);
}

int hub_is_valid_elf_file(const char *path) {
    if (!path) return 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    unsigned char magic[4] = {0};
    size_t n = fread(magic, 1, sizeof(magic), fp);
    fclose(fp);
    return (n == 4 && magic[0] == 0x7f && magic[1] == 'E' &&
            magic[2] == 'L' && magic[3] == 'F');
}

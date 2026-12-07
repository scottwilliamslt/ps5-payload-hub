#include "launcher.h"
#include "hub.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LOADER_CONNECT_TIMEOUT_MS  6000
#define LOADER_TRANSFER_TIMEOUT_MS 30000
#define LOADER_RETRY_INTERVAL_MS   250

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L);
}

static int wait_writable(int fd, long long deadline) {
    for (;;) {
        long long left = deadline - now_ms();
        if (left <= 0) {
            errno = ETIMEDOUT;
            return -1;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        int rc = poll(&pfd, 1, left > 150 ? 150 : (int)left);
        if (rc > 0) {
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                errno = EIO;
                return -1;
            }
            if (pfd.revents & POLLOUT) return 0;
        } else if (rc < 0 && errno != EINTR) {
            return -1;
        }
    }
}

static int connect_once(int sock, const struct sockaddr_in *addr, long long deadline) {
    if (connect(sock, (const struct sockaddr *)addr, sizeof(*addr)) == 0) {
        return 0;
    }
    if (errno != EINPROGRESS && errno != EWOULDBLOCK && errno != EINTR) {
        return -1;
    }
    int waited = wait_writable(sock, deadline);
    int wait_err = errno;
    int so_err = 0;
    socklen_t len = sizeof(so_err);
    if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0) {
        return -1;
    }
    if (so_err != 0) {
        errno = so_err;
        return -1;
    }
    if (waited != 0) {
        errno = wait_err;
        return -1;
    }
    return 0;
}

static int connect_elfldr(uint16_t port) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    long long deadline = now_ms() + LOADER_CONNECT_TIMEOUT_MS;
    int attempts = 0;

    for (;;) {
        int sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock < 0) return -1;

        int flags = fcntl(sock, F_GETFL, 0);
        if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
            int err = errno;
            close(sock);
            errno = err;
            return -1;
        }

        attempts++;
        if (connect_once(sock, &addr, deadline) == 0) {
            if (attempts > 1) {
                hub_log("Connected to elfldr:%u after %d attempts", port, attempts);
            }
            return sock;
        }

        int err = errno;
        close(sock);

        if (err != ECONNREFUSED) {
            errno = err;
            return -1;
        }
        if (now_ms() >= deadline) {
            errno = ETIMEDOUT;
            return -1;
        }
        hub_sleep_ms(LOADER_RETRY_INTERVAL_MS);
    }
}

int hub_launch_payload(const char *path, uint16_t port) {
    if (!path || !path[0]) return -1;

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        hub_log("Cannot open payload %s: %s", path, strerror(errno));
        return -1;
    }

    int sock = connect_elfldr(port);
    if (sock < 0) {
        hub_log("Failed to connect to elfldr (127.0.0.1:%u): %s", port, strerror(errno));
        close(fd);
        return -1;
    }

    long long deadline = now_ms() + LOADER_TRANSFER_TIMEOUT_MS;
    unsigned char buf[16384];
    size_t total_sent = 0;
    int failed = 0;

    for (;;) {
        ssize_t nread = read(fd, buf, sizeof(buf));
        if (nread < 0) {
            if (errno == EINTR) continue;
            failed = 1;
            break;
        }
        if (nread == 0) break;

        size_t off = 0;
        while (off < (size_t)nread) {
#ifdef MSG_NOSIGNAL
            int flags = MSG_NOSIGNAL;
#else
            int flags = 0;
#endif
            ssize_t sent = send(sock, buf + off, (size_t)nread - off, flags);
            if (sent > 0) {
                off += (size_t)sent;
                total_sent += (size_t)sent;
            } else if (sent < 0 && errno == EINTR) {
                continue;
            } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (wait_writable(sock, deadline) != 0) {
                    failed = 1;
                    break;
                }
            } else {
                failed = 1;
                break;
            }
        }
        if (failed) break;
    }

    close(sock);
    close(fd);

    if (failed || total_sent == 0) {
        hub_log("Payload send failed for %s (%zu bytes sent)", path, total_sent);
        return -1;
    }

    hub_log("Launched %s (%zu bytes sent to elfldr:%u)", path, total_sent, port);
    return 0;
}

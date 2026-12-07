#include "dns_fallback.h"
#include "hub.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* ── Pure RFC 1035 A-record query builder & response parser ── */

size_t hub_dns_build_query(const char *host, uint16_t id,
                           unsigned char *buf, size_t buf_size) {
    if (!host || !host[0] || !buf || buf_size < 32) return 0;

    memset(buf, 0, 12);
    buf[0] = (unsigned char)(id >> 8);
    buf[1] = (unsigned char)(id & 0xff);
    buf[2] = 0x01; /* RD = 1 (recursion desired) */
    buf[5] = 0x01; /* QDCOUNT = 1 */

    size_t pos = 12;
    const char *p = host;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t label_len = dot ? (size_t)(dot - p) : strlen(p);
        if (label_len == 0 || label_len > 63 || pos + 1 + label_len + 5 > buf_size) {
            return 0;
        }
        buf[pos++] = (unsigned char)label_len;
        memcpy(buf + pos, p, label_len);
        pos += label_len;
        if (!dot) break;
        p = dot + 1;
        if (!*p) break; /* allow trailing dot */
    }

    if (pos + 5 > buf_size) return 0;
    buf[pos++] = 0x00; /* root label */
    buf[pos++] = 0x00;
    buf[pos++] = 0x01; /* QTYPE = A */
    buf[pos++] = 0x00;
    buf[pos++] = 0x01; /* QCLASS = IN */
    return pos;
}

static int skip_dns_name(const unsigned char *pkt, size_t len, size_t *offset) {
    size_t pos = *offset;
    int jumps = 0;
    while (pos < len) {
        unsigned char c = pkt[pos];
        if (c == 0) {
            *offset = pos + 1;
            return 0;
        }
        if ((c & 0xc0) == 0xc0) {
            if (pos + 1 >= len) return -1;
            *offset = pos + 2;
            return 0;
        }
        if ((c & 0xc0) != 0) return -1;
        pos += 1 + c;
        if (++jumps > 128) return -1;
    }
    return -1;
}

int hub_dns_parse_a_response(const unsigned char *pkt, size_t len,
                             uint16_t expected_id, uint32_t *ipv4_out) {
    if (!pkt || len < 12 || !ipv4_out) return -1;

    uint16_t id = (uint16_t)((pkt[0] << 8) | pkt[1]);
    if (id != expected_id) return -1;

    /* Must be a response (QR=1) with RCODE=0 (NOERROR) */
    if ((pkt[2] & 0x80) == 0) return -1;
    if ((pkt[3] & 0x0f) != 0) return -1;

    uint16_t qdcount = (uint16_t)((pkt[4] << 8) | pkt[5]);
    uint16_t ancount = (uint16_t)((pkt[6] << 8) | pkt[7]);
    if (ancount == 0) return -1;

    size_t pos = 12;
    for (uint16_t i = 0; i < qdcount; i++) {
        if (skip_dns_name(pkt, len, &pos) != 0 || pos + 4 > len) return -1;
        pos += 4;
    }

    for (uint16_t i = 0; i < ancount; i++) {
        if (skip_dns_name(pkt, len, &pos) != 0 || pos + 10 > len) return -1;
        uint16_t rtype  = (uint16_t)((pkt[pos] << 8) | pkt[pos + 1]);
        uint16_t rclass = (uint16_t)((pkt[pos + 2] << 8) | pkt[pos + 3]);
        uint16_t rdlen  = (uint16_t)((pkt[pos + 8] << 8) | pkt[pos + 9]);
        pos += 10;
        if (pos + rdlen > len) return -1;

        if (rtype == 1 && rclass == 1 && rdlen == 4) {
            memcpy(ipv4_out, pkt + pos, 4); /* network byte order */
            return 0;
        }
        pos += rdlen;
    }

    return -1;
}

#ifndef HUB_HOST_TEST

extern int sceNetCtlGetInfo(int code, void *info);

#define NET_CTL_INFO_PRIMARY_DNS   17
#define NET_CTL_INFO_SECONDARY_DNS 18
#define NET_CTL_INFO_BUFFER_SIZE   256
#define DNS_FALLBACK_TIMEOUT_SEC   2

int __real_getaddrinfo(const char *, const char *,
                       const struct addrinfo *, struct addrinfo **);

static int query_dns_server(const char *host, struct in_addr server, uint32_t *addr_out) {
    static unsigned counter = 0;
    uint16_t id = (uint16_t)(((unsigned)time(NULL) * 2654435761u) ^ ++counter);
    unsigned char pkt[HUB_DNS_MAX_PACKET];
    size_t qlen = hub_dns_build_query(host, id, pkt, sizeof(pkt));
    if (qlen == 0) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    struct timeval tv = { DNS_FALLBACK_TIMEOUT_SEC, 0 };
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr = server;

    int rc = -1;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
        connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0 &&
        send(fd, pkt, qlen, 0) == (ssize_t)qlen) {
        for (int tries = 0; tries < 4 && rc != 0; tries++) {
            ssize_t got = recv(fd, pkt, sizeof(pkt), 0);
            if (got <= 0) break;
            rc = hub_dns_parse_a_response(pkt, (size_t)got, id, addr_out);
        }
    }
    close(fd);
    return rc;
}

static int get_ps5_dns(int code, struct in_addr *out) {
    char buf[NET_CTL_INFO_BUFFER_SIZE];
    memset(buf, 0, sizeof(buf));
    if (sceNetCtlGetInfo(code, buf) != 0) return -1;
    buf[sizeof(buf) - 1] = '\0';
    if (!inet_aton(buf, out) || out->s_addr == INADDR_ANY) return -1;
    return 0;
}

static int fallback_resolve(const char *host, char *ip_out, size_t ip_size) {
    struct in_addr servers[3];
    size_t count = 0;

    /* 1. Try PS5 Primary & Secondary DNS (includes 127.0.0.1 if nanoDNS is configured) */
    if (get_ps5_dns(NET_CTL_INFO_PRIMARY_DNS, &servers[count]) == 0) count++;
    if (get_ps5_dns(NET_CTL_INFO_SECONDARY_DNS, &servers[count]) == 0) count++;

    /* 2. Also try local nanoDNS on 127.0.0.1 if not already listed */
    struct in_addr loopback;
    inet_aton("127.0.0.1", &loopback);
    int has_lo = 0;
    for (size_t i = 0; i < count; i++) {
        if (servers[i].s_addr == loopback.s_addr) has_lo = 1;
    }
    if (!has_lo && count < 3) servers[count++] = loopback;

    for (size_t i = 0; i < count; i++) {
        uint32_t ipv4 = 0;
        if (query_dns_server(host, servers[i], &ipv4) == 0) {
            if (inet_ntop(AF_INET, &ipv4, ip_out, (socklen_t)ip_size)) {
                return 0;
            }
        }
    }
    return -1;
}

int __wrap_getaddrinfo(const char *node, const char *service,
                       const struct addrinfo *hints, struct addrinfo **res) {
    int rc = __real_getaddrinfo(node, service, hints, res);
    if (rc != EAI_FAIL || !node || (hints && (hints->ai_flags & AI_NUMERICHOST))) {
        return rc;
    }
    struct in_addr numeric;
    if (inet_aton(node, &numeric)) return rc;

    char ip[INET_ADDRSTRLEN];
    if (fallback_resolve(node, ip, sizeof(ip)) != 0) return rc;

    struct addrinfo numeric_hints;
    if (hints) {
        numeric_hints = *hints;
    } else {
        memset(&numeric_hints, 0, sizeof(numeric_hints));
    }
    numeric_hints.ai_flags |= AI_NUMERICHOST;
    return __real_getaddrinfo(ip, service, &numeric_hints, res);
}

#endif /* HUB_HOST_TEST */

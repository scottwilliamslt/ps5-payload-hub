#ifndef HUB_DNS_FALLBACK_H
#define HUB_DNS_FALLBACK_H

#include <stddef.h>
#include <stdint.h>

#define HUB_DNS_MAX_PACKET 512

/* Pure DNS wire helpers (unit-tested on host) */
size_t hub_dns_build_query(const char *host, uint16_t id,
                           unsigned char *buf, size_t buf_size);

int    hub_dns_parse_a_response(const unsigned char *pkt, size_t len,
                                uint16_t expected_id, uint32_t *ipv4_out);

#endif /* HUB_DNS_FALLBACK_H */

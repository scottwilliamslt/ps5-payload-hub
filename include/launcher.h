#ifndef HUB_LAUNCHER_H
#define HUB_LAUNCHER_H

#include <stdint.h>

/* Send a local .elf or .bin payload to the running PS5 elfldr on 127.0.0.1:port */
int hub_launch_payload(const char *path, uint16_t port);

#endif /* HUB_LAUNCHER_H */

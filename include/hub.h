#ifndef HUB_H
#define HUB_H

#include <stddef.h>
#include <stdint.h>

#define HUB_VERSION "1.0.0"
#define HUB_NAME    "ps5_hub.elf"

/* Default PS5 filesystem paths (overridable for host unit tests) */
#ifndef HUB_BASE_DIR
#define HUB_BASE_DIR       "/data/ps5_hub"
#endif

#ifndef HUB_PAYLOADS_DIR
#define HUB_PAYLOADS_DIR   HUB_BASE_DIR "/payloads"
#endif

#ifndef HUB_CONFIG_PATH
#define HUB_CONFIG_PATH    HUB_BASE_DIR "/config.json"
#endif

#ifndef HUB_STATE_PATH
#define HUB_STATE_PATH     HUB_BASE_DIR "/state.json"
#endif

#ifndef HUB_CATALOG_PATH
#define HUB_CATALOG_PATH   HUB_BASE_DIR "/catalog.json"
#endif

#ifndef HUB_LOG_PATH
#define HUB_LOG_PATH       HUB_BASE_DIR "/hub.log"
#endif

#ifndef HUB_AUTOLOADER_DIR
#define HUB_AUTOLOADER_DIR "/data/ps5_autoloader"
#endif

#ifndef HUB_USB_PAYLOADS_DIR
#define HUB_USB_PAYLOADS_DIR "/mnt/usb0/ps5_hub/payloads"
#endif

#ifndef HUB_ELFLDR_PORT
#define HUB_ELFLDR_PORT    9021
#endif

#define HUB_MAX_PAYLOADS   64
#define HUB_MAX_CATALOG    128
#define HUB_MAX_PATH       1024
#define HUB_MAX_URL        1024
#define HUB_MAX_NAME       256
#define HUB_MAX_TAG        64
#define HUB_MAX_REPO       160
#define HUB_MAX_PATTERN    128

/* Logging and PS5 toast notifications (src/notify.c) */
void hub_log_init(const char *log_path);
void hub_log_close(void);
void hub_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void hub_notify_enable(int enabled);
void hub_notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Utility helpers */
int  hub_mkdir_p(const char *dir);
int  hub_file_exists(const char *path);
int  hub_copy_file_atomic(const char *src, const char *dst);
void hub_sleep_ms(uint32_t ms);
int  hub_wildcard_match(const char *pattern, const char *str);
int  hub_is_payload_filename(const char *name);
int  hub_is_valid_elf_file(const char *path);

#endif /* HUB_H */

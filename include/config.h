#ifndef HUB_CONFIG_H
#define HUB_CONFIG_H

#include "hub.h"
#include <stdint.h>

typedef struct {
    char     name[HUB_MAX_NAME];          /* Friendly display name */
    char     filename[HUB_MAX_NAME];      /* Local filename in payloads/ */
    char     repo[HUB_MAX_REPO];          /* GitHub "owner/repo" (empty if unmanaged) */
    char     asset_pattern[HUB_MAX_PATTERN]; /* Release asset glob, e.g. "ps5upload-*.elf" */
    int      enabled;                     /* 1 = launch on boot */
    int      auto_update;                 /* 1 = check GitHub releases */
    int      priority;                    /* Lower runs first (kstuff = 10, others = 50+) */
    uint32_t delay_after_ms;              /* Pause after launching this payload */
    int      discovered;                  /* 1 = auto-discovered from payloads/ folder */
} PayloadEntry;

typedef struct {
    char id[HUB_MAX_NAME];
    char name[HUB_MAX_NAME];
    char stem[HUB_MAX_NAME];              /* Prefix/stem matched against dropped filenames */
    char filename[HUB_MAX_NAME];          /* Canonical local filename */
    char repo[HUB_MAX_REPO];              /* GitHub "owner/repo" */
    char asset_pattern[HUB_MAX_PATTERN];  /* Release asset glob */
} CatalogEntry;

typedef struct {
    int  notifications;                   /* Show PS5 toast notifications */
    int  auto_update;                     /* Enable background GitHub updater */
    int  import_from_usb;                 /* Copy new payloads from /mnt/usb0/ps5_hub/payloads */
    uint32_t default_delay_ms;            /* Default pause between payloads */
    uint32_t update_start_delay_ms;       /* Wait after launches before checking GitHub */
    uint32_t connect_timeout_sec;         /* HTTP connect timeout */
    uint32_t download_timeout_sec;        /* HTTP transfer timeout */

    /* Self-update configuration */
    int  self_update_enabled;
    char self_update_repo[HUB_MAX_REPO];
    char self_update_asset[HUB_MAX_PATTERN];
    char self_install_path[HUB_MAX_PATH]; /* Default: /data/ps5_autoloader/ps5_hub.elf */

    /* WebKit Autoloader auto-update configuration */
    int  webkit_update_enabled;
    int  webkit_auto_run_installer;
    char webkit_repo[HUB_MAX_REPO];
    char webkit_asset[HUB_MAX_PATTERN];

    /* Optional remote catalog JSON URL for matching future drop-in payloads */
    char catalog_url[HUB_MAX_URL];

    /* Managed + discovered payloads */
    PayloadEntry payloads[HUB_MAX_PAYLOADS];
    size_t       payload_count;
} HubConfig;

typedef struct {
    CatalogEntry entries[HUB_MAX_CATALOG];
    size_t       count;
} HubCatalog;

/* Populate default configuration with the 6 core payloads */
void hub_config_set_defaults(HubConfig *cfg);

/* Load config.json; creates default config.json if missing */
int  hub_config_load_or_create(const char *path, HubConfig *cfg);

/* Save config.json atomically */
int  hub_config_save(const char *path, const HubConfig *cfg);

/* Load built-in catalog and merge optional catalog.json */
void hub_catalog_init(HubCatalog *cat, const char *catalog_json_path);

/* Match a dropped filename (e.g., "ftpsrv.elf" or "etaHEN-2.0b.bin") against catalog */
const CatalogEntry *hub_catalog_match(const HubCatalog *cat, const char *filename);

/* Scan payloads directory (and optionally USB) for dropped .elf/.bin files */
void hub_config_discover_payloads(HubConfig *cfg, const HubCatalog *cat,
                                  const char *payloads_dir,
                                  const char *usb_payloads_dir);

/* Sort payloads by priority ascending, then filename ascending */
void hub_config_sort_payloads(HubConfig *cfg);

#endif /* HUB_CONFIG_H */

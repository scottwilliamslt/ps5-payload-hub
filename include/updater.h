#ifndef HUB_UPDATER_H
#define HUB_UPDATER_H

#include "config.h"
#include "state.h"

typedef struct {
    char tag_name[HUB_MAX_TAG];
    char asset_name[HUB_MAX_NAME];
    char download_url[HUB_MAX_URL];
} GithubReleaseAsset;

typedef struct {
    int payloads_updated;
    int payloads_failed;
    int self_updated;
    int webkit_updated;
    char webkit_new_tag[HUB_MAX_TAG];
    char webkit_installer_path[HUB_MAX_PATH];
} UpdateSummary;

/* Parse GitHub /releases/latest JSON and find an asset matching pattern (glob).
 * Exposed for host-side unit tests. */
int hub_github_parse_release(const char *json, const char *asset_pattern,
                             GithubReleaseAsset *out);

/* Query GitHub API for latest release of owner/repo matching asset_pattern */
int hub_github_fetch_latest(const char *repo, const char *asset_pattern,
                            uint32_t connect_timeout_sec,
                            uint32_t transfer_timeout_sec,
                            GithubReleaseAsset *out);

/* Download a URL atomically to dst_path, verifying ELF magic when require_elf=1 */
int hub_download_file_atomic(const char *url, const char *dst_path,
                             uint32_t connect_timeout_sec,
                             uint32_t transfer_timeout_sec,
                             int require_elf);

/* Bootstrap any enabled managed payload that is missing from payloads_dir */
int hub_bootstrap_missing_payloads(const HubConfig *cfg, HubState *state,
                                   const char *payloads_dir);

/* Run full post-launch update pass (payloads + self + webkit-autoloader + catalog) */
void hub_run_updates(const HubConfig *cfg, HubState *state,
                     const char *payloads_dir,
                     const char *state_path,
                     const char *catalog_path,
                     UpdateSummary *summary);

#endif /* HUB_UPDATER_H */

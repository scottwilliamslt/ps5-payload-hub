#include "updater.h"
#include "json_util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#ifndef HUB_HOST_TEST
#include <curl/curl.h>
#include "assets_cacert_pem.h"
#endif

#define HUB_API_MAX_BYTES     (512 * 1024)
#define HUB_PAYLOAD_MAX_BYTES (64 * 1024 * 1024)

/* ── Pure JSON Release Parser (unit-testable on host) ──────── */

int hub_github_parse_release(const char *json, const char *asset_pattern,
                             GithubReleaseAsset *out) {
    if (!json || !out) return -1;
    memset(out, 0, sizeof(*out));

    if (json_object_get_string(json, "tag_name", out->tag_name, sizeof(out->tag_name)) != 0 ||
        !out->tag_name[0]) {
        return -1;
    }

    const char *assets = json_object_get(json, "assets");
    if (!assets || *assets != '[') return -1;

    const char *p = json_skip_ws(assets + 1);
    int matched = 0;

    while (p && *p && *p != ']') {
        if (*p != '{') break;

        char name[HUB_MAX_NAME] = {0};
        char url[HUB_MAX_URL] = {0};
        if (json_object_get_string(p, "name", name, sizeof(name)) == 0 &&
            json_object_get_string(p, "browser_download_url", url, sizeof(url)) == 0 &&
            strncasecmp(url, "https://", 8) == 0) {

            int is_match = 0;
            if (asset_pattern && asset_pattern[0]) {
                is_match = hub_wildcard_match(asset_pattern, name);
            } else {
                const char *ext = strrchr(name, '.');
                if (ext && strcasecmp(ext, ".elf") == 0 &&
                    !strstr(name, "ps4") && !strstr(name, "PS4")) {
                    is_match = 1;
                }
            }

            if (is_match) {
                snprintf(out->asset_name, sizeof(out->asset_name), "%s", name);
                snprintf(out->download_url, sizeof(out->download_url), "%s", url);
                matched = 1;
                break;
            }
        }

        p = json_skip_value(p);
        if (!p) break;
        p = json_skip_ws(p);
        if (*p == ',') p = json_skip_ws(p + 1);
    }

    return matched ? 0 : -1;
}

/* ── libcurl HTTPS Implementation (PS5 build) ──────────────── */

#ifndef HUB_HOST_TEST

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    size_t limit;
} MemBuf;

static size_t write_mem_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MemBuf *mb = (MemBuf *)userdata;
    if (size && nmemb > SIZE_MAX / size) return 0;
    size_t bytes = size * nmemb;
    if (bytes > mb->limit - mb->len) return 0;

    if (mb->len + bytes + 1 > mb->cap) {
        size_t new_cap = mb->cap ? mb->cap * 2 : 16384;
        while (new_cap < mb->len + bytes + 1) {
            if (new_cap > mb->limit) {
                new_cap = mb->limit + 1;
                break;
            }
            new_cap *= 2;
        }
        char *grown = (char *)realloc(mb->data, new_cap);
        if (!grown) return 0;
        mb->data = grown;
        mb->cap = new_cap;
    }

    memcpy(mb->data + mb->len, ptr, bytes);
    mb->len += bytes;
    mb->data[mb->len] = '\0';
    return bytes;
}

typedef struct {
    FILE  *fp;
    size_t written;
    size_t limit;
} FileBuf;

static size_t write_file_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FileBuf *fb = (FileBuf *)userdata;
    if (size && nmemb > SIZE_MAX / size) return 0;
    size_t bytes = size * nmemb;
    if (bytes > fb->limit - fb->written) return 0;
    size_t n = fwrite(ptr, 1, bytes, fb->fp);
    fb->written += n;
    return n;
}

static CURLcode apply_common_curl_opts(CURL *curl, const char *url,
                                       uint32_t connect_timeout_sec,
                                       uint32_t transfer_timeout_sec) {
    CURLcode rc;
    struct curl_blob ca_blob;
    ca_blob.data = (void *)assets_cacert_pem;
    ca_blob.len  = (size_t)assets_cacert_pem_len;
    ca_blob.flags = CURL_BLOB_COPY;

    if ((rc = curl_easy_setopt(curl, CURLOPT_URL, url)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, (long)connect_timeout_sec)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)transfer_timeout_sec)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_USERAGENT, "ps5-payload-hub/" HUB_VERSION)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &ca_blob)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L)) != CURLE_OK) return rc;
#if LIBCURL_VERSION_NUM >= 0x075500
    if ((rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https")) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https")) != CURLE_OK) return rc;
#else
    if ((rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS)) != CURLE_OK) return rc;
    if ((rc = curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS)) != CURLE_OK) return rc;
#endif
    return CURLE_OK;
}

int hub_github_fetch_latest(const char *repo, const char *asset_pattern,
                            uint32_t connect_timeout_sec,
                            uint32_t transfer_timeout_sec,
                            GithubReleaseAsset *out) {
    if (!repo || !repo[0] || !strchr(repo, '/') || !out) return -1;

    char url[HUB_MAX_URL];
    int n = snprintf(url, sizeof(url),
                     "https://api.github.com/repos/%s/releases/latest", repo);
    if (n < 0 || (size_t)n >= sizeof(url)) return -1;

    CURL *curl = curl_easy_init();
    if (!curl) return -1;

    MemBuf mb = { NULL, 0, 0, HUB_API_MAX_BYTES };
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");

    CURLcode rc = apply_common_curl_opts(curl, url, connect_timeout_sec, transfer_timeout_sec);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_mem_cb);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mb);
    if (rc == CURLE_OK) rc = curl_easy_perform(curl);

    long http_code = 0;
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK || http_code != 200 || !mb.data || mb.len == 0) {
        hub_log("GitHub API query failed for %s (curl=%d, http=%ld)", repo, (int)rc, http_code);
        free(mb.data);
        return -1;
    }

    int parsed = hub_github_parse_release(mb.data, asset_pattern, out);
    free(mb.data);
    if (parsed != 0) {
        hub_log("No matching release asset '%s' in %s", asset_pattern ? asset_pattern : "*.elf", repo);
        return -1;
    }
    return 0;
}

int hub_download_file_atomic(const char *url, const char *dst_path,
                             uint32_t connect_timeout_sec,
                             uint32_t transfer_timeout_sec,
                             int require_elf) {
    if (!url || !dst_path || strncasecmp(url, "https://", 8) != 0) return -1;

    char tmp[HUB_MAX_PATH];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", dst_path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;

    FILE *fp = fopen(tmp, "wb");
    if (!fp) {
        hub_log("Cannot create temp file %s: %s", tmp, strerror(errno));
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        unlink(tmp);
        return -1;
    }

    FileBuf fb = { fp, 0, HUB_PAYLOAD_MAX_BYTES };
    CURLcode rc = apply_common_curl_opts(curl, url, connect_timeout_sec, transfer_timeout_sec);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_file_cb);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fb);
    if (rc == CURLE_OK) rc = curl_easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)HUB_PAYLOAD_MAX_BYTES);
    if (rc == CURLE_OK) rc = curl_easy_perform(curl);

    long http_code = 0;
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }
    curl_easy_cleanup(curl);

    int failed = (rc != CURLE_OK || http_code != 200 || fb.written == 0 || ferror(fp));
    if (!failed && fflush(fp) != 0) failed = 1;
    if (!failed && fsync(fileno(fp)) != 0) failed = 1;
    if (fclose(fp) != 0) failed = 1;

    if (failed) {
        hub_log("Download failed for %s (curl=%d, http=%ld, bytes=%zu)",
                url, (int)rc, http_code, fb.written);
        unlink(tmp);
        return -1;
    }

    if (require_elf && !hub_is_valid_elf_file(tmp)) {
        hub_log("Downloaded file failed ELF magic validation: %s", url);
        unlink(tmp);
        return -1;
    }

    if (rename(tmp, dst_path) != 0) {
        hub_log("Atomic rename failed (%s -> %s): %s", tmp, dst_path, strerror(errno));
        unlink(tmp);
        return -1;
    }

    hub_log("Downloaded %zu bytes -> %s", fb.written, dst_path);
    return 0;
}

#else /* HUB_HOST_TEST stubs */

int hub_github_fetch_latest(const char *repo, const char *asset_pattern,
                            uint32_t connect_timeout_sec,
                            uint32_t transfer_timeout_sec,
                            GithubReleaseAsset *out) {
    (void)repo; (void)asset_pattern; (void)connect_timeout_sec;
    (void)transfer_timeout_sec; (void)out;
    return -1;
}

int hub_download_file_atomic(const char *url, const char *dst_path,
                             uint32_t connect_timeout_sec,
                             uint32_t transfer_timeout_sec,
                             int require_elf) {
    (void)url; (void)dst_path; (void)connect_timeout_sec;
    (void)transfer_timeout_sec; (void)require_elf;
    return -1;
}

#endif /* HUB_HOST_TEST */

static int file_wants_elf_check(const char *filename) {
    const char *ext = strrchr(filename, '.');
    return (ext && strcasecmp(ext, ".elf") == 0);
}

static int update_single_payload(const PayloadEntry *e,
                                 const HubConfig *cfg,
                                 HubState *state,
                                 const char *payloads_dir,
                                 int force_if_missing) {
    if (!e->repo[0] || !e->auto_update) return 0;

    char dst[HUB_MAX_PATH];
    snprintf(dst, sizeof(dst), "%s/%s", payloads_dir, e->filename);
    int exists = hub_file_exists(dst);

    if (force_if_missing && exists) return 0;

    GithubReleaseAsset rel;
    if (hub_github_fetch_latest(e->repo, e->asset_pattern,
                                cfg->connect_timeout_sec,
                                cfg->download_timeout_sec, &rel) != 0) {
        return -1;
    }

    const char *cur_tag = hub_state_get_tag(state, e->repo);
    if (exists && cur_tag && strcmp(cur_tag, rel.tag_name) == 0) {
        hub_log("[%s] Already up to date (%s)", e->name, cur_tag);
        return 0;
    }

    hub_log("[%s] Updating %s -> %s (%s)",
            e->name, cur_tag ? cur_tag : "none", rel.tag_name, rel.asset_name);

    int req_elf = file_wants_elf_check(e->filename);
    if (hub_download_file_atomic(rel.download_url, dst,
                                 cfg->connect_timeout_sec,
                                 cfg->download_timeout_sec, req_elf) != 0) {
        return -1;
    }

    hub_state_set_tag(state, e->repo, rel.tag_name);
    return 1;
}

int hub_bootstrap_missing_payloads(const HubConfig *cfg, HubState *state,
                                   const char *payloads_dir) {
    int missing = 0;
    for (size_t i = 0; i < cfg->payload_count; i++) {
        const PayloadEntry *e = &cfg->payloads[i];
        if (!e->enabled || !e->repo[0]) continue;
        char path[HUB_MAX_PATH];
        snprintf(path, sizeof(path), "%s/%s", payloads_dir, e->filename);
        if (!hub_file_exists(path)) missing++;
    }
    if (missing == 0) return 0;

    hub_notify("PS5 Hub: First-run bootstrap (%d missing payload%s)...",
               missing, missing == 1 ? "" : "s");

    int downloaded = 0;
    for (size_t i = 0; i < cfg->payload_count; i++) {
        const PayloadEntry *e = &cfg->payloads[i];
        if (!e->enabled || !e->repo[0]) continue;
        int rc = update_single_payload(e, cfg, state, payloads_dir, 1);
        if (rc == 1) downloaded++;
    }
    return downloaded;
}

void hub_run_updates(const HubConfig *cfg, HubState *state,
                     const char *payloads_dir,
                     const char *state_path,
                     const char *catalog_path,
                     UpdateSummary *summary) {
    memset(summary, 0, sizeof(*summary));
    if (!cfg->auto_update) return;

    int state_dirty = 0;

    /* 1. Optional remote catalog refresh */
    if (cfg->catalog_url[0] && catalog_path && catalog_path[0]) {
        if (hub_download_file_atomic(cfg->catalog_url, catalog_path,
                                     cfg->connect_timeout_sec,
                                     cfg->download_timeout_sec, 0) == 0) {
            hub_log("Refreshed remote catalog: %s", catalog_path);
        }
    }

    /* 2. Check & stage payload updates for next boot */
    for (size_t i = 0; i < cfg->payload_count; i++) {
        const PayloadEntry *e = &cfg->payloads[i];
        if (!e->auto_update || !e->repo[0]) continue;

        int rc = update_single_payload(e, cfg, state, payloads_dir, 0);
        if (rc == 1) {
            summary->payloads_updated++;
            state_dirty = 1;
        } else if (rc < 0) {
            summary->payloads_failed++;
        }
    }

    /* 3. Self-update ps5_hub.elf in /data/ps5_autoloader/ */
    if (cfg->self_update_enabled && cfg->self_update_repo[0] && cfg->self_install_path[0]) {
        GithubReleaseAsset rel;
        if (hub_github_fetch_latest(cfg->self_update_repo, cfg->self_update_asset,
                                    cfg->connect_timeout_sec,
                                    cfg->download_timeout_sec, &rel) == 0) {
            char cur_ver[HUB_MAX_TAG];
            snprintf(cur_ver, sizeof(cur_ver), "v%s", HUB_VERSION);
            char key[HUB_MAX_REPO + 16];
            snprintf(key, sizeof(key), "self:%s", cfg->self_update_repo);
            const char *recorded = hub_state_get_tag(state, key);

            int already = (strcmp(rel.tag_name, HUB_VERSION) == 0 ||
                           strcmp(rel.tag_name, cur_ver) == 0 ||
                           (recorded && strcmp(recorded, rel.tag_name) == 0));

            if (!already) {
                hub_log("[Self] Updating %s -> %s", cur_ver, rel.tag_name);
                if (hub_download_file_atomic(rel.download_url, cfg->self_install_path,
                                             cfg->connect_timeout_sec,
                                             cfg->download_timeout_sec, 1) == 0) {
                    hub_state_set_tag(state, key, rel.tag_name);
                    summary->self_updated = 1;
                    state_dirty = 1;
                }
            }
        }
    }

    /* 4. Check itsPLK/ps5-webkit-autoloader installer update */
    if (cfg->webkit_update_enabled && cfg->webkit_repo[0]) {
        GithubReleaseAsset rel;
        if (hub_github_fetch_latest(cfg->webkit_repo, cfg->webkit_asset,
                                    cfg->connect_timeout_sec,
                                    cfg->download_timeout_sec, &rel) == 0) {
            char key[HUB_MAX_REPO + 16];
            snprintf(key, sizeof(key), "webkit:%s", cfg->webkit_repo);
            const char *recorded = hub_state_get_tag(state, key);

            if (!recorded || strcmp(recorded, rel.tag_name) != 0) {
                char installer_path[HUB_MAX_PATH];
                snprintf(installer_path, sizeof(installer_path),
                         "%s/webkit-autoloader-installer.elf", HUB_BASE_DIR);

                hub_log("[WebKit Autoloader] New release %s (was %s)",
                        rel.tag_name, recorded ? recorded : "untracked");

                if (hub_download_file_atomic(rel.download_url, installer_path,
                                             cfg->connect_timeout_sec,
                                             cfg->download_timeout_sec, 1) == 0) {
                    summary->webkit_updated = 1;
                    snprintf(summary->webkit_new_tag, sizeof(summary->webkit_new_tag),
                             "%s", rel.tag_name);
                    snprintf(summary->webkit_installer_path,
                             sizeof(summary->webkit_installer_path),
                             "%s", installer_path);
                    /* Note: state tag is saved after installer launches in main.c */
                }
            } else {
                hub_log("[WebKit Autoloader] Already up to date (%s)", recorded);
            }
        }
    }

    if (state_dirty && state_path) {
        hub_state_save(state_path, state);
    }
}

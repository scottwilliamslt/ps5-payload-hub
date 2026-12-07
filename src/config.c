#include "config.h"
#include "json_util.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void add_default_payload(HubConfig *cfg,
                                const char *name,
                                const char *filename,
                                const char *repo,
                                const char *asset_pattern,
                                int priority,
                                uint32_t delay_after_ms) {
    if (cfg->payload_count >= HUB_MAX_PAYLOADS) return;
    PayloadEntry *e = &cfg->payloads[cfg->payload_count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    snprintf(e->filename, sizeof(e->filename), "%s", filename);
    snprintf(e->repo, sizeof(e->repo), "%s", repo);
    snprintf(e->asset_pattern, sizeof(e->asset_pattern), "%s", asset_pattern);
    e->enabled = 1;
    e->auto_update = repo[0] ? 1 : 0;
    e->priority = priority;
    e->delay_after_ms = delay_after_ms;
    e->discovered = 0;
}

void hub_config_set_defaults(HubConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->notifications = 1;
    cfg->auto_update = 1;
    cfg->import_from_usb = 1;
    cfg->default_delay_ms = 1500;
    cfg->update_start_delay_ms = 3000;
    cfg->connect_timeout_sec = 8;
    cfg->download_timeout_sec = 60;

    /* Self-update configuration */
    cfg->self_update_enabled = 1;
    snprintf(cfg->self_update_repo, sizeof(cfg->self_update_repo),
             "scottwilliamslt/ps5-payload-hub");
    snprintf(cfg->self_update_asset, sizeof(cfg->self_update_asset), "ps5_hub.elf");
    snprintf(cfg->self_install_path, sizeof(cfg->self_install_path),
             "%s/%s", HUB_AUTOLOADER_DIR, HUB_NAME);

    /* WebKit Autoloader auto-updater */
    cfg->webkit_update_enabled = 1;
    cfg->webkit_auto_run_installer = 1;
    snprintf(cfg->webkit_repo, sizeof(cfg->webkit_repo),
             "itsPLK/ps5-webkit-autoloader");
    snprintf(cfg->webkit_asset, sizeof(cfg->webkit_asset),
             "webkit-autoloader-installer_*.elf");

    snprintf(cfg->catalog_url, sizeof(cfg->catalog_url),
             "https://raw.githubusercontent.com/scottwilliamslt/ps5-payload-hub/main/config/catalog.json");

    /* Requested 6 core payloads: kstuff-ng first with 10s pause, then the rest */
    add_default_payload(cfg, "kstuff-ng", "kstuff.elf",
                        "EchoStretch/kstuff-ng", "kstuff.elf", 10, 10000);
    add_default_payload(cfg, "nanoDNS", "nanodns.elf",
                        "drakmor/nanoDNS", "nanodns.elf", 20, 1500);
    add_default_payload(cfg, "ShadowMountPlus", "shadowmountplus.elf",
                        "drakmor/ShadowMountPlus", "shadowmountplus.elf", 30, 1500);
    add_default_payload(cfg, "PS5Upload", "ps5upload.elf",
                        "phantomptr/ps5upload", "ps5upload-*.elf", 40, 1500);
    add_default_payload(cfg, "Payload Manager", "pldmgr.elf",
                        "itsPLK/ps5-payload-manager", "pldmgr_*.elf", 50, 1500);
    add_default_payload(cfg, "ftpsrv", "ftpsrv-ps5.elf",
                        "ps5-payload-dev/ftpsrv", "ftpsrv-ps5.elf", 60, 1000);
}

static char *read_entire_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz < 0 || sz > 2 * 1024 * 1024) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[n] = '\0';
    return buf;
}

static void parse_payload_array(const char *arr, HubConfig *cfg) {
    const char *p = json_skip_ws(arr);
    if (!p || *p != '[') return;
    p = json_skip_ws(p + 1);

    cfg->payload_count = 0;
    while (p && *p && *p != ']' && cfg->payload_count < HUB_MAX_PAYLOADS) {
        if (*p != '{') break;

        PayloadEntry e;
        memset(&e, 0, sizeof(e));
        e.enabled = 1;
        e.auto_update = 1;
        e.priority = 100 + (int)cfg->payload_count;
        e.delay_after_ms = cfg->default_delay_ms;

        json_object_get_string(p, "name", e.name, sizeof(e.name));
        json_object_get_string(p, "filename", e.filename, sizeof(e.filename));
        json_object_get_string(p, "repo", e.repo, sizeof(e.repo));
        json_object_get_string(p, "asset_pattern", e.asset_pattern, sizeof(e.asset_pattern));
        json_object_get_bool(p, "enabled", &e.enabled);
        json_object_get_bool(p, "auto_update", &e.auto_update);

        int64_t tmp = 0;
        if (json_object_get_int(p, "priority", &tmp) == 0) {
            e.priority = (int)tmp;
        }
        if (json_object_get_int(p, "delay_after_ms", &tmp) == 0 && tmp >= 0) {
            e.delay_after_ms = (uint32_t)tmp;
        }

        if (e.filename[0] && hub_is_payload_filename(e.filename)) {
            if (!e.name[0]) {
                snprintf(e.name, sizeof(e.name), "%s", e.filename);
            }
            if (!e.asset_pattern[0] && e.repo[0]) {
                snprintf(e.asset_pattern, sizeof(e.asset_pattern), "%s", e.filename);
            }
            cfg->payloads[cfg->payload_count++] = e;
        }

        p = json_skip_value(p);
        if (!p) break;
        p = json_skip_ws(p);
        if (*p == ',') p = json_skip_ws(p + 1);
    }
}

int hub_config_save(const char *path, const HubConfig *cfg) {
    if (!path || !cfg) return -1;

    char tmp[HUB_MAX_PATH];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;

    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;

    fprintf(fp, "{\n");
    fprintf(fp, "  \"notifications\": %s,\n", cfg->notifications ? "true" : "false");
    fprintf(fp, "  \"auto_update\": %s,\n", cfg->auto_update ? "true" : "false");
    fprintf(fp, "  \"import_from_usb\": %s,\n", cfg->import_from_usb ? "true" : "false");
    fprintf(fp, "  \"default_delay_ms\": %u,\n", cfg->default_delay_ms);
    fprintf(fp, "  \"update_start_delay_ms\": %u,\n", cfg->update_start_delay_ms);
    fprintf(fp, "  \"connect_timeout_sec\": %u,\n", cfg->connect_timeout_sec);
    fprintf(fp, "  \"download_timeout_sec\": %u,\n", cfg->download_timeout_sec);
    fprintf(fp, "  \"catalog_url\": ");
    json_write_escaped_string(fp, cfg->catalog_url);
    fprintf(fp, ",\n");

    fprintf(fp, "  \"self_update\": {\n");
    fprintf(fp, "    \"enabled\": %s,\n", cfg->self_update_enabled ? "true" : "false");
    fprintf(fp, "    \"repo\": ");
    json_write_escaped_string(fp, cfg->self_update_repo);
    fprintf(fp, ",\n");
    fprintf(fp, "    \"asset_pattern\": ");
    json_write_escaped_string(fp, cfg->self_update_asset);
    fprintf(fp, ",\n");
    fprintf(fp, "    \"install_path\": ");
    json_write_escaped_string(fp, cfg->self_install_path);
    fprintf(fp, "\n  },\n");

    fprintf(fp, "  \"webkit_autoloader\": {\n");
    fprintf(fp, "    \"enabled\": %s,\n", cfg->webkit_update_enabled ? "true" : "false");
    fprintf(fp, "    \"auto_run_installer\": %s,\n", cfg->webkit_auto_run_installer ? "true" : "false");
    fprintf(fp, "    \"repo\": ");
    json_write_escaped_string(fp, cfg->webkit_repo);
    fprintf(fp, ",\n");
    fprintf(fp, "    \"asset_pattern\": ");
    json_write_escaped_string(fp, cfg->webkit_asset);
    fprintf(fp, "\n  },\n");

    fprintf(fp, "  \"payloads\": [\n");
    size_t written = 0;
    for (size_t i = 0; i < cfg->payload_count; i++) {
        const PayloadEntry *e = &cfg->payloads[i];
        if (e->discovered) continue;
        if (written > 0) fprintf(fp, ",\n");
        fprintf(fp, "    {\n");
        fprintf(fp, "      \"name\": ");
        json_write_escaped_string(fp, e->name);
        fprintf(fp, ",\n");
        fprintf(fp, "      \"filename\": ");
        json_write_escaped_string(fp, e->filename);
        fprintf(fp, ",\n");
        fprintf(fp, "      \"repo\": ");
        json_write_escaped_string(fp, e->repo);
        fprintf(fp, ",\n");
        fprintf(fp, "      \"asset_pattern\": ");
        json_write_escaped_string(fp, e->asset_pattern);
        fprintf(fp, ",\n");
        fprintf(fp, "      \"enabled\": %s,\n", e->enabled ? "true" : "false");
        fprintf(fp, "      \"auto_update\": %s,\n", e->auto_update ? "true" : "false");
        fprintf(fp, "      \"priority\": %d,\n", e->priority);
        fprintf(fp, "      \"delay_after_ms\": %u\n", e->delay_after_ms);
        fprintf(fp, "    }");
        written++;
    }
    fprintf(fp, "\n  ]\n}\n");

    int err = ferror(fp) != 0;
    if (!err && fflush(fp) != 0) err = 1;
    if (!err && fsync(fileno(fp)) != 0) err = 1;
    if (fclose(fp) != 0) err = 1;
    if (err) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int hub_config_load_or_create(const char *path, HubConfig *cfg) {
    hub_config_set_defaults(cfg);

    char *json = read_entire_file(path);
    if (!json) {
        hub_log("Config not found at %s; writing defaults.", path);
        hub_config_save(path, cfg);
        return 0;
    }

    int64_t num = 0;
    json_object_get_bool(json, "notifications", &cfg->notifications);
    json_object_get_bool(json, "auto_update", &cfg->auto_update);
    json_object_get_bool(json, "import_from_usb", &cfg->import_from_usb);
    if (json_object_get_int(json, "default_delay_ms", &num) == 0 && num >= 0) {
        cfg->default_delay_ms = (uint32_t)num;
    }
    if (json_object_get_int(json, "update_start_delay_ms", &num) == 0 && num >= 0) {
        cfg->update_start_delay_ms = (uint32_t)num;
    }
    if (json_object_get_int(json, "connect_timeout_sec", &num) == 0 && num > 0) {
        cfg->connect_timeout_sec = (uint32_t)num;
    }
    if (json_object_get_int(json, "download_timeout_sec", &num) == 0 && num > 0) {
        cfg->download_timeout_sec = (uint32_t)num;
    }
    json_object_get_string(json, "catalog_url", cfg->catalog_url, sizeof(cfg->catalog_url));

    const char *self_obj = json_object_get(json, "self_update");
    if (self_obj && *self_obj == '{') {
        json_object_get_bool(self_obj, "enabled", &cfg->self_update_enabled);
        json_object_get_string(self_obj, "repo", cfg->self_update_repo, sizeof(cfg->self_update_repo));
        json_object_get_string(self_obj, "asset_pattern", cfg->self_update_asset, sizeof(cfg->self_update_asset));
        json_object_get_string(self_obj, "install_path", cfg->self_install_path, sizeof(cfg->self_install_path));
    }

    const char *webkit_obj = json_object_get(json, "webkit_autoloader");
    if (webkit_obj && *webkit_obj == '{') {
        json_object_get_bool(webkit_obj, "enabled", &cfg->webkit_update_enabled);
        json_object_get_bool(webkit_obj, "auto_run_installer", &cfg->webkit_auto_run_installer);
        json_object_get_string(webkit_obj, "repo", cfg->webkit_repo, sizeof(cfg->webkit_repo));
        json_object_get_string(webkit_obj, "asset_pattern", cfg->webkit_asset, sizeof(cfg->webkit_asset));
    }

    const char *payloads_arr = json_object_get(json, "payloads");
    if (payloads_arr && *payloads_arr == '[') {
        parse_payload_array(payloads_arr, cfg);
    }

    free(json);
    return 0;
}

/* ── Built-in + Updateable Catalog ─────────────────────────── */

static void catalog_add_or_replace(HubCatalog *cat,
                                   const char *id,
                                   const char *name,
                                   const char *stem,
                                   const char *filename,
                                   const char *repo,
                                   const char *asset_pattern) {
    if (!id || !id[0] || !repo || !repo[0]) return;
    for (size_t i = 0; i < cat->count; i++) {
        if (strcasecmp(cat->entries[i].id, id) == 0) {
            snprintf(cat->entries[i].name, sizeof(cat->entries[i].name), "%s", name);
            snprintf(cat->entries[i].stem, sizeof(cat->entries[i].stem), "%s", stem);
            snprintf(cat->entries[i].filename, sizeof(cat->entries[i].filename), "%s", filename);
            snprintf(cat->entries[i].repo, sizeof(cat->entries[i].repo), "%s", repo);
            snprintf(cat->entries[i].asset_pattern, sizeof(cat->entries[i].asset_pattern), "%s", asset_pattern);
            return;
        }
    }
    if (cat->count >= HUB_MAX_CATALOG) return;
    CatalogEntry *c = &cat->entries[cat->count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->id, sizeof(c->id), "%s", id);
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->stem, sizeof(c->stem), "%s", stem);
    snprintf(c->filename, sizeof(c->filename), "%s", filename);
    snprintf(c->repo, sizeof(c->repo), "%s", repo);
    snprintf(c->asset_pattern, sizeof(c->asset_pattern), "%s", asset_pattern);
}

void hub_catalog_init(HubCatalog *cat, const char *catalog_json_path) {
    memset(cat, 0, sizeof(*cat));

    /* Built-in trusted catalog (core 6 + common PS5 homebrew payloads) */
    catalog_add_or_replace(cat, "kstuff-ng", "kstuff-ng", "kstuff",
                           "kstuff.elf", "EchoStretch/kstuff-ng", "kstuff.elf");
    catalog_add_or_replace(cat, "nanodns", "nanoDNS", "nanodns",
                           "nanodns.elf", "drakmor/nanoDNS", "nanodns.elf");
    catalog_add_or_replace(cat, "shadowmountplus", "ShadowMountPlus", "shadowmount",
                           "shadowmountplus.elf", "drakmor/ShadowMountPlus", "shadowmountplus.elf");
    catalog_add_or_replace(cat, "ps5upload", "PS5Upload", "ps5upload",
                           "ps5upload.elf", "phantomptr/ps5upload", "ps5upload-*.elf");
    catalog_add_or_replace(cat, "pldmgr", "Payload Manager", "pldmgr",
                           "pldmgr.elf", "itsPLK/ps5-payload-manager", "pldmgr_*.elf");
    catalog_add_or_replace(cat, "ftpsrv", "ftpsrv", "ftpsrv",
                           "ftpsrv-ps5.elf", "ps5-payload-dev/ftpsrv", "ftpsrv-ps5.elf");
    catalog_add_or_replace(cat, "websrv", "websrv", "websrv",
                           "websrv-ps5.elf", "ps5-payload-dev/websrv", "websrv-ps5.elf");
    catalog_add_or_replace(cat, "klogsrv", "klogsrv", "klogsrv",
                           "klogsrv-ps5.elf", "ps5-payload-dev/klogsrv", "klogsrv-ps5.elf");
    catalog_add_or_replace(cat, "shsrv", "shsrv", "shsrv",
                           "shsrv-ps5.elf", "ps5-payload-dev/shsrv", "shsrv-ps5.elf");
    catalog_add_or_replace(cat, "gdbsrv", "gdbsrv", "gdbsrv",
                           "gdbsrv-ps5.elf", "ps5-payload-dev/gdbsrv", "gdbsrv-ps5.elf");
    catalog_add_or_replace(cat, "offact", "offact", "offact",
                           "offact-ps5.elf", "ps5-payload-dev/offact", "offact-ps5.elf");
    catalog_add_or_replace(cat, "elfldr", "elfldr", "elfldr",
                           "elfldr-ps5.elf", "ps5-payload-dev/elfldr", "elfldr-ps5.elf");
    catalog_add_or_replace(cat, "etahen", "etaHEN", "etahen",
                           "etaHEN.bin", "etaHEN/etaHEN", "etaHEN*.bin");

    if (!catalog_json_path || !catalog_json_path[0]) return;
    char *json = read_entire_file(catalog_json_path);
    if (!json) return;

    const char *arr = json_object_get(json, "catalog");
    if (!arr) arr = json_skip_ws(json);
    if (arr && *arr == '[') {
        const char *p = json_skip_ws(arr + 1);
        while (p && *p && *p != ']') {
            if (*p != '{') break;
            char id[HUB_MAX_NAME] = {0};
            char name[HUB_MAX_NAME] = {0};
            char stem[HUB_MAX_NAME] = {0};
            char filename[HUB_MAX_NAME] = {0};
            char repo[HUB_MAX_REPO] = {0};
            char pattern[HUB_MAX_PATTERN] = {0};

            json_object_get_string(p, "id", id, sizeof(id));
            json_object_get_string(p, "name", name, sizeof(name));
            json_object_get_string(p, "stem", stem, sizeof(stem));
            json_object_get_string(p, "filename", filename, sizeof(filename));
            json_object_get_string(p, "repo", repo, sizeof(repo));
            json_object_get_string(p, "asset_pattern", pattern, sizeof(pattern));

            if (id[0] && repo[0]) {
                if (!name[0]) snprintf(name, sizeof(name), "%s", id);
                if (!stem[0]) snprintf(stem, sizeof(stem), "%s", id);
                if (!filename[0]) snprintf(filename, sizeof(filename), "%s.elf", id);
                if (!pattern[0]) snprintf(pattern, sizeof(pattern), "%s", filename);
                catalog_add_or_replace(cat, id, name, stem, filename, repo, pattern);
            }

            p = json_skip_value(p);
            if (!p) break;
            p = json_skip_ws(p);
            if (*p == ',') p = json_skip_ws(p + 1);
        }
    }

    free(json);
}

static void normalize_stem(const char *filename, char *out, size_t out_size) {
    size_t j = 0;
    for (size_t i = 0; filename[i] && filename[i] != '.' && j + 1 < out_size; i++) {
        unsigned char c = (unsigned char)filename[i];
        if (isalnum(c)) {
            out[j++] = (char)tolower(c);
        }
    }
    out[j] = '\0';
}

const CatalogEntry *hub_catalog_match(const HubCatalog *cat, const char *filename) {
    if (!cat || !filename || !filename[0]) return NULL;

    /* 1. Exact filename or wildcard asset_pattern match */
    for (size_t i = 0; i < cat->count; i++) {
        if (strcasecmp(cat->entries[i].filename, filename) == 0 ||
            hub_wildcard_match(cat->entries[i].asset_pattern, filename)) {
            return &cat->entries[i];
        }
    }

    /* 2. Normalized prefix match (e.g. "websrv-v0.15.elf" -> stem "websrv") */
    char norm_file[HUB_MAX_NAME];
    normalize_stem(filename, norm_file, sizeof(norm_file));
    if (!norm_file[0]) return NULL;

    for (size_t i = 0; i < cat->count; i++) {
        char norm_stem[HUB_MAX_NAME];
        normalize_stem(cat->entries[i].stem, norm_stem, sizeof(norm_stem));
        if (norm_stem[0] && strncmp(norm_file, norm_stem, strlen(norm_stem)) == 0) {
            return &cat->entries[i];
        }
    }
    return NULL;
}

static int is_reserved_filename(const char *name) {
    return (hub_wildcard_match("ps5_hub*.elf", name) ||
            hub_wildcard_match("webkit-autoloader-installer*.elf", name));
}

static int config_has_filename(const HubConfig *cfg, const char *filename) {
    for (size_t i = 0; i < cfg->payload_count; i++) {
        if (strcasecmp(cfg->payloads[i].filename, filename) == 0) return 1;
    }
    return 0;
}

static void import_usb_payloads(const char *usb_dir, const char *dst_dir) {
    if (!usb_dir || !usb_dir[0] || !dst_dir) return;
    DIR *dp = opendir(usb_dir);
    if (!dp) return;

    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL) {
        if (!hub_is_payload_filename(ent->d_name) || is_reserved_filename(ent->d_name)) {
            continue;
        }
        char src[HUB_MAX_PATH];
        char dst[HUB_MAX_PATH];
        snprintf(src, sizeof(src), "%s/%s", usb_dir, ent->d_name);
        snprintf(dst, sizeof(dst), "%s/%s", dst_dir, ent->d_name);

        struct stat st_src, st_dst;
        if (stat(src, &st_src) != 0 || !S_ISREG(st_src.st_mode)) continue;
        if (stat(dst, &st_dst) == 0 && st_dst.st_mtime >= st_src.st_mtime) {
            continue; /* Keep existing newer/same internal payload */
        }

        if (hub_copy_file_atomic(src, dst) == 0) {
            hub_log("Imported payload from USB: %s -> %s", src, dst);
        }
    }
    closedir(dp);
}

void hub_config_discover_payloads(HubConfig *cfg, const HubCatalog *cat,
                                  const char *payloads_dir,
                                  const char *usb_payloads_dir) {
    if (!cfg || !payloads_dir) return;

    if (cfg->import_from_usb && usb_payloads_dir && usb_payloads_dir[0]) {
        import_usb_payloads(usb_payloads_dir, payloads_dir);
    }

    DIR *dp = opendir(payloads_dir);
    if (!dp) return;

    struct dirent *ent;
    while ((ent = readdir(dp)) != NULL && cfg->payload_count < HUB_MAX_PAYLOADS) {
        if (!hub_is_payload_filename(ent->d_name) || is_reserved_filename(ent->d_name)) {
            continue;
        }
        if (config_has_filename(cfg, ent->d_name)) {
            continue;
        }

        PayloadEntry *e = &cfg->payloads[cfg->payload_count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->filename, sizeof(e->filename), "%s", ent->d_name);
        e->enabled = 1;
        e->priority = 500;
        e->delay_after_ms = cfg->default_delay_ms;
        e->discovered = 1;

        const CatalogEntry *matched = hub_catalog_match(cat, ent->d_name);
        if (matched) {
            snprintf(e->name, sizeof(e->name), "%s", matched->name);
            snprintf(e->repo, sizeof(e->repo), "%s", matched->repo);
            snprintf(e->asset_pattern, sizeof(e->asset_pattern), "%s", matched->asset_pattern);
            e->auto_update = 1;
            hub_log("Auto-discovered dropped payload '%s' -> matched catalog repo %s",
                    e->filename, e->repo);
        } else {
            snprintf(e->name, sizeof(e->name), "%s", ent->d_name);
            e->auto_update = 0;
            hub_log("Auto-discovered custom dropped payload '%s' (no catalog repo)",
                    e->filename);
        }
    }
    closedir(dp);
}

static int compare_payloads(const void *a, const void *b) {
    const PayloadEntry *pa = (const PayloadEntry *)a;
    const PayloadEntry *pb = (const PayloadEntry *)b;
    if (pa->priority != pb->priority) {
        return (pa->priority < pb->priority) ? -1 : 1;
    }
    return strcasecmp(pa->filename, pb->filename);
}

void hub_config_sort_payloads(HubConfig *cfg) {
    if (!cfg || cfg->payload_count <= 1) return;
    qsort(cfg->payloads, cfg->payload_count, sizeof(PayloadEntry), compare_payloads);
}

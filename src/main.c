/*
 * PS5 Payload Hub - Headless Ordered Payload Loader & Auto-Updater
 *
 * Boot flow:
 *   1. Launched directly by ps5-webkit-autoloader via /data/ps5_autoloader/autoload.txt
 *   2. Ensures /data/ps5_hub/payloads/ & config.json exist, discovers dropped payloads
 *   3. Bootstraps any missing managed payloads on first run (if online)
 *   4. Launches payloads in priority order (kstuff-ng first -> 10s pause -> rest)
 *   5. Runs post-launch GitHub auto-updater in background to stage updates for next boot
 *   6. Auto-updates self (ps5_hub.elf) and ps5-webkit-autoloader installer when released
 */

#include "hub.h"
#include "config.h"
#include "state.h"
#include "launcher.h"
#include "updater.h"

#include <curl/curl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

extern int sceNetCtlInit(void);

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    syscall(SYS_thr_set_name, -1, HUB_NAME);
    signal(SIGPIPE, SIG_IGN);

    hub_mkdir_p(HUB_BASE_DIR);
    hub_mkdir_p(HUB_PAYLOADS_DIR);
    hub_log_init(HUB_LOG_PATH);

    hub_log("=== PS5 Payload Hub v%s starting ===", HUB_VERSION);

    /* Initialize networking & libcurl (best-effort; offline still works) */
    sceNetCtlInit();
    curl_global_init(CURL_GLOBAL_DEFAULT);

    /* 1. Load config, state, and trusted catalog */
    HubConfig cfg;
    HubState  state;
    HubCatalog catalog;

    hub_config_load_or_create(HUB_CONFIG_PATH, &cfg);
    hub_notify_enable(cfg.notifications);
    hub_state_load(HUB_STATE_PATH, &state);
    hub_catalog_init(&catalog, HUB_CATALOG_PATH);

    /* 2. Discover any extra dropped .elf/.bin files (internal + USB) */
    hub_config_discover_payloads(&cfg, &catalog, HUB_PAYLOADS_DIR,
                                 cfg.import_from_usb ? HUB_USB_PAYLOADS_DIR : NULL);
    hub_config_sort_payloads(&cfg);

    /* 3. First-run bootstrap: fetch any missing managed payloads before launching */
    if (cfg.auto_update) {
        int bootstrapped = hub_bootstrap_missing_payloads(&cfg, &state, HUB_PAYLOADS_DIR);
        if (bootstrapped > 0) {
            hub_state_save(HUB_STATE_PATH, &state);
        }
    }

    /* 4. Ordered headless launch sequence */
    size_t enabled_total = 0;
    for (size_t i = 0; i < cfg.payload_count; i++) {
        if (cfg.payloads[i].enabled) enabled_total++;
    }

    hub_notify("PS5 Hub v%s: Launching %zu payload%s...",
               HUB_VERSION, enabled_total, enabled_total == 1 ? "" : "s");

    size_t launched = 0;
    size_t failed = 0;

    for (size_t i = 0; i < cfg.payload_count; i++) {
        const PayloadEntry *e = &cfg.payloads[i];
        if (!e->enabled) continue;

        char path[HUB_MAX_PATH];
        snprintf(path, sizeof(path), "%s/%s", HUB_PAYLOADS_DIR, e->filename);

        if (!hub_file_exists(path)) {
            hub_log("Skipping missing payload: %s (%s)", e->name, path);
            failed++;
            continue;
        }

        hub_log("Launching [%d] %s (%s)...", e->priority, e->name, e->filename);
        if (hub_launch_payload(path, HUB_ELFLDR_PORT) == 0) {
            launched++;
            /* Check if there are more enabled payloads after this one */
            int has_more = 0;
            for (size_t j = i + 1; j < cfg.payload_count; j++) {
                if (cfg.payloads[j].enabled) {
                    has_more = 1;
                    break;
                }
            }
            if (has_more && e->delay_after_ms > 0) {
                hub_log("Waiting %u ms after %s...", e->delay_after_ms, e->name);
                if (e->delay_after_ms >= 5000) {
                    hub_notify("PS5 Hub: %s loaded, waiting %us...",
                               e->name, e->delay_after_ms / 1000);
                }
                hub_sleep_ms(e->delay_after_ms);
            }
        } else {
            failed++;
            hub_notify("PS5 Hub: Failed to launch %s", e->name);
        }
    }

    if (failed == 0) {
        hub_notify("PS5 Hub: Loaded %zu/%zu payloads", launched, enabled_total);
    } else {
        hub_notify("PS5 Hub: Loaded %zu/%zu (%zu failed - see hub.log)",
                   launched, enabled_total, failed);
    }

    /* 5. Post-launch GitHub auto-updater (stages updates for next boot) */
    if (cfg.auto_update) {
        if (cfg.update_start_delay_ms > 0) {
            hub_log("Waiting %u ms before checking GitHub updates...",
                    cfg.update_start_delay_ms);
            hub_sleep_ms(cfg.update_start_delay_ms);
        }

        UpdateSummary summary;
        hub_run_updates(&cfg, &state, HUB_PAYLOADS_DIR, HUB_STATE_PATH,
                        HUB_CATALOG_PATH, &summary);

        if (summary.payloads_updated > 0 || summary.self_updated) {
            hub_notify("PS5 Hub: Staged %d payload%s%s for next boot",
                       summary.payloads_updated,
                       summary.payloads_updated == 1 ? "" : "s",
                       summary.self_updated ? " + Hub self-update" : "");
        }

        /* 6. Auto-run WebKit Autoloader installer at the very end if updated */
        if (summary.webkit_updated && summary.webkit_installer_path[0]) {
            char key[HUB_MAX_REPO + 16];
            snprintf(key, sizeof(key), "webkit:%s", cfg.webkit_repo);

            if (cfg.webkit_auto_run_installer) {
                hub_notify("PS5 Hub: Updating WebKit Autoloader to %s...",
                           summary.webkit_new_tag);
                if (hub_launch_payload(summary.webkit_installer_path,
                                       HUB_ELFLDR_PORT) == 0) {
                    hub_state_set_tag(&state, key, summary.webkit_new_tag);
                    hub_state_save(HUB_STATE_PATH, &state);
                    hub_notify("WebKit Autoloader updated to %s — reboot when ready!",
                               summary.webkit_new_tag);
                } else {
                    hub_notify("PS5 Hub: Failed to run WebKit Autoloader installer");
                }
            } else {
                hub_state_set_tag(&state, key, summary.webkit_new_tag);
                hub_state_save(HUB_STATE_PATH, &state);
                hub_notify("WebKit Autoloader %s downloaded to %s",
                           summary.webkit_new_tag, summary.webkit_installer_path);
            }
        }
    }

    curl_global_cleanup();
    hub_log("=== PS5 Payload Hub finished cleanly ===");
    hub_log_close();
    return 0;
}

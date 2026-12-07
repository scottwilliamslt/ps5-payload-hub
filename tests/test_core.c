#include "hub.h"
#include "config.h"
#include "state.h"
#include "updater.h"
#include "dns_fallback.h"

#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_wildcard(void) {
    assert(hub_wildcard_match("ps5upload-*.elf", "ps5upload-13.1.12.elf") == 1);
    assert(hub_wildcard_match("ps5upload-*.elf", "PS5Upload-13.1.12.apk") == 0);
    assert(hub_wildcard_match("pldmgr_*.elf", "pldmgr_v0.6.6.elf") == 1);
    assert(hub_wildcard_match("webkit-autoloader-installer_*.elf",
                              "webkit-autoloader-installer_v0.8.4.elf") == 1);
    assert(hub_wildcard_match("ftpsrv-ps5.elf", "ftpsrv-ps4.elf") == 0);
    assert(hub_wildcard_match("ftpsrv-ps5.elf", "ftpsrv-ps5.elf") == 1);
    printf("PASS: test_wildcard\n");
}

static void test_github_parse(void) {
    const char *sample_json =
        "{\n"
        "  \"tag_name\": \"v13.1.12\",\n"
        "  \"name\": \"v13.1.12\",\n"
        "  \"assets\": [\n"
        "    {\n"
        "      \"name\": \"PS5Upload-13.1.12-android.apk\",\n"
        "      \"browser_download_url\": \"https://github.com/phantomptr/ps5upload/releases/download/v13.1.12/PS5Upload-13.1.12-android.apk\"\n"
        "    },\n"
        "    {\n"
        "      \"name\": \"ps5upload-13.1.12.elf\",\n"
        "      \"browser_download_url\": \"https://github.com/phantomptr/ps5upload/releases/download/v13.1.12/ps5upload-13.1.12.elf\"\n"
        "    }\n"
        "  ]\n"
        "}\n";

    GithubReleaseAsset out;
    assert(hub_github_parse_release(sample_json, "ps5upload-*.elf", &out) == 0);
    assert(strcmp(out.tag_name, "v13.1.12") == 0);
    assert(strcmp(out.asset_name, "ps5upload-13.1.12.elf") == 0);
    assert(strstr(out.download_url, "ps5upload-13.1.12.elf") != NULL);

    /* Ensure non-matching pattern fails cleanly */
    assert(hub_github_parse_release(sample_json, "nonexistent*.elf", &out) != 0);
    printf("PASS: test_github_parse\n");
}

static void test_config_and_discovery(void) {
    const char *base_tmp = getenv("TMPDIR");
    if (!base_tmp || !base_tmp[0]) base_tmp = "/tmp";
    char tmp_dir[HUB_MAX_PATH];
    snprintf(tmp_dir, sizeof(tmp_dir), "%s/ps5hub_test_XXXXXX", base_tmp);
    assert(mkdtemp(tmp_dir) != NULL);

    char cfg_path[HUB_MAX_PATH];
    char payloads_dir[HUB_MAX_PATH];
    snprintf(cfg_path, sizeof(cfg_path), "%s/config.json", tmp_dir);
    snprintf(payloads_dir, sizeof(payloads_dir), "%s/payloads", tmp_dir);
    assert(hub_mkdir_p(payloads_dir) == 0);

    HubConfig cfg;
    assert(hub_config_load_or_create(cfg_path, &cfg) == 0);
    assert(cfg.payload_count == 6);
    assert(strcmp(cfg.payloads[0].filename, "kstuff.elf") == 0);
    assert(cfg.payloads[0].delay_after_ms == 10000);

    /* Reload from written JSON and verify values preserved */
    HubConfig reloaded;
    assert(hub_config_load_or_create(cfg_path, &reloaded) == 0);
    assert(reloaded.payload_count == 6);
    assert(strcmp(reloaded.payloads[0].filename, "kstuff.elf") == 0);
    assert(reloaded.payloads[0].delay_after_ms == 10000);
    assert(strcmp(reloaded.webkit_repo, "itsPLK/ps5-webkit-autoloader") == 0);

    /* Drop extra payloads into folder: one known in catalog, one unknown, one reserved */
    char p1[HUB_MAX_PATH], p2[HUB_MAX_PATH], p3[HUB_MAX_PATH];
    snprintf(p1, sizeof(p1), "%s/websrv.elf", payloads_dir);
    snprintf(p2, sizeof(p2), "%s/custom_tool.bin", payloads_dir);
    snprintf(p3, sizeof(p3), "%s/ps5_hub.elf", payloads_dir);

    FILE *f = fopen(p1, "wb"); assert(f); fwrite("\x7f""ELF", 1, 4, f); fclose(f);
    f = fopen(p2, "wb"); assert(f); fwrite("BIN!", 1, 4, f); fclose(f);
    f = fopen(p3, "wb"); assert(f); fwrite("\x7f""ELF", 1, 4, f); fclose(f);

    assert(hub_is_valid_elf_file(p1) == 1);
    assert(hub_is_valid_elf_file(p2) == 0);

    HubCatalog cat;
    hub_catalog_init(&cat, NULL);
    hub_config_discover_payloads(&reloaded, &cat, payloads_dir, NULL);
    hub_config_sort_payloads(&reloaded);

    /* Expect 6 default + 2 discovered (ps5_hub.elf must be skipped) */
    assert(reloaded.payload_count == 8);
    assert(strcmp(reloaded.payloads[0].filename, "kstuff.elf") == 0);

    int found_websrv = 0, found_custom = 0;
    for (size_t i = 0; i < reloaded.payload_count; i++) {
        if (strcmp(reloaded.payloads[i].filename, "websrv.elf") == 0) {
            assert(strcmp(reloaded.payloads[i].repo, "ps5-payload-dev/websrv") == 0);
            assert(reloaded.payloads[i].auto_update == 1);
            found_websrv = 1;
        }
        if (strcmp(reloaded.payloads[i].filename, "custom_tool.bin") == 0) {
            assert(reloaded.payloads[i].auto_update == 0);
            found_custom = 1;
        }
    }
    assert(found_websrv && found_custom);

    unlink(p1); unlink(p2); unlink(p3); unlink(cfg_path);
    rmdir(payloads_dir); rmdir(tmp_dir);
    printf("PASS: test_config_and_discovery\n");
}

static void test_state_roundtrip(void) {
    const char *base_tmp = getenv("TMPDIR");
    if (!base_tmp || !base_tmp[0]) base_tmp = "/tmp";
    char tmp_path[HUB_MAX_PATH];
    snprintf(tmp_path, sizeof(tmp_path), "%s/ps5hub_state_XXXXXX", base_tmp);
    int fd = mkstemp(tmp_path);
    assert(fd >= 0);
    close(fd);

    HubState st;
    hub_state_init(&st);
    assert(hub_state_set_tag(&st, "EchoStretch/kstuff-ng", "v1.04") == 0);
    assert(hub_state_set_tag(&st, "webkit:itsPLK/ps5-webkit-autoloader", "v0.8.4") == 0);
    assert(hub_state_save(tmp_path, &st) == 0);

    HubState loaded;
    assert(hub_state_load(tmp_path, &loaded) == 0);
    assert(strcmp(hub_state_get_tag(&loaded, "EchoStretch/kstuff-ng"), "v1.04") == 0);
    assert(strcmp(hub_state_get_tag(&loaded, "webkit:itsPLK/ps5-webkit-autoloader"), "v0.8.4") == 0);

    unlink(tmp_path);
    printf("PASS: test_state_roundtrip\n");
}

static void test_dns_wire(void) {
    unsigned char q[HUB_DNS_MAX_PACKET];
    size_t qlen = hub_dns_build_query("api.github.com", 0x1234, q, sizeof(q));
    assert(qlen > 12);
    assert(q[0] == 0x12 && q[1] == 0x34);

    /* Minimal valid DNS A-record response with compressed name pointer 0xc00c */
    unsigned char resp[HUB_DNS_MAX_PACKET];
    memcpy(resp, q, qlen);
    resp[2] = 0x81; /* QR=1, RD=1 */
    resp[3] = 0x80; /* RA=1, RCODE=0 */
    resp[7] = 0x01; /* ANCOUNT=1 */

    size_t pos = qlen;
    unsigned char ans[] = {
        0xc0, 0x0c,             /* Name pointer -> offset 12 */
        0x00, 0x01,             /* TYPE A */
        0x00, 0x01,             /* CLASS IN */
        0x00, 0x00, 0x00, 0x3c, /* TTL 60 */
        0x00, 0x04,             /* RDLENGTH 4 */
        140, 82, 121, 6         /* IPv4 140.82.121.6 */
    };
    memcpy(resp + pos, ans, sizeof(ans));
    pos += sizeof(ans);

    uint32_t ip = 0;
    assert(hub_dns_parse_a_response(resp, pos, 0x1234, &ip) == 0);
    char ip_str[INET_ADDRSTRLEN];
    assert(inet_ntop(AF_INET, &ip, ip_str, sizeof(ip_str)) != NULL);
    assert(strcmp(ip_str, "140.82.121.6") == 0);
    assert(hub_dns_parse_a_response(resp, pos, 0x9999, &ip) != 0);
    printf("PASS: test_dns_wire\n");
}

int main(void) {
    test_wildcard();
    test_github_parse();
    test_config_and_discovery();
    test_state_roundtrip();
    test_dns_wire();
    printf("ALL HOST TESTS PASSED!\n");
    return 0;
}

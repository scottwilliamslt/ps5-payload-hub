#include "state.h"
#include "json_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

void hub_state_init(HubState *state) {
    if (!state) return;
    memset(state, 0, sizeof(*state));
}

int hub_state_load(const char *path, HubState *state) {
    hub_state_init(state);
    if (!path || !state) return -1;

    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -1;
    }
    long sz = ftell(fp);
    if (sz < 0 || sz > 512 * 1024) {
        fclose(fp);
        return -1;
    }
    rewind(fp);
    char *json = (char *)malloc((size_t)sz + 1);
    if (!json) {
        fclose(fp);
        return -1;
    }
    size_t n = fread(json, 1, (size_t)sz, fp);
    fclose(fp);
    json[n] = '\0';

    const char *tags_obj = json_object_get(json, "tags");
    if (!tags_obj) tags_obj = json_skip_ws(json);
    if (tags_obj && *tags_obj == '{') {
        const char *p = json_skip_ws(tags_obj + 1);
        while (p && *p && *p != '}') {
            char key[HUB_MAX_REPO] = {0};
            char val[HUB_MAX_TAG] = {0};
            p = json_parse_string(p, key, sizeof(key));
            if (!p) break;
            p = json_skip_ws(p);
            if (*p != ':') break;
            p = json_skip_ws(p + 1);
            if (*p == '"') {
                p = json_parse_string(p, val, sizeof(val));
                if (!p) break;
                if (key[0] && val[0]) {
                    hub_state_set_tag(state, key, val);
                }
            } else {
                p = json_skip_value(p);
                if (!p) break;
            }
            p = json_skip_ws(p);
            if (*p == ',') p = json_skip_ws(p + 1);
        }
    }

    free(json);
    return 0;
}

int hub_state_save(const char *path, const HubState *state) {
    if (!path || !state) return -1;

    char tmp[HUB_MAX_PATH];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;

    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;

    fprintf(fp, "{\n  \"tags\": {\n");
    for (size_t i = 0; i < state->count; i++) {
        fprintf(fp, "    ");
        json_write_escaped_string(fp, state->entries[i].key);
        fprintf(fp, ": ");
        json_write_escaped_string(fp, state->entries[i].tag);
        fprintf(fp, "%s\n", (i + 1 < state->count) ? "," : "");
    }
    fprintf(fp, "  }\n}\n");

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

const char *hub_state_get_tag(const HubState *state, const char *key) {
    if (!state || !key || !key[0]) return NULL;
    for (size_t i = 0; i < state->count; i++) {
        if (strcasecmp(state->entries[i].key, key) == 0) {
            return state->entries[i].tag;
        }
    }
    return NULL;
}

int hub_state_set_tag(HubState *state, const char *key, const char *tag) {
    if (!state || !key || !key[0] || !tag) return -1;
    for (size_t i = 0; i < state->count; i++) {
        if (strcasecmp(state->entries[i].key, key) == 0) {
            snprintf(state->entries[i].tag, sizeof(state->entries[i].tag), "%s", tag);
            return 0;
        }
    }
    size_t cap = sizeof(state->entries) / sizeof(state->entries[0]);
    if (state->count >= cap) return -1;
    snprintf(state->entries[state->count].key, sizeof(state->entries[0].key), "%s", key);
    snprintf(state->entries[state->count].tag, sizeof(state->entries[0].tag), "%s", tag);
    state->count++;
    return 0;
}

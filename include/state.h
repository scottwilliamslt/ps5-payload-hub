#ifndef HUB_STATE_H
#define HUB_STATE_H

#include "hub.h"

typedef struct {
    char key[HUB_MAX_REPO + 16]; /* Usually "owner/repo", "self:...", or "webkit:..." */
    char tag[HUB_MAX_TAG];       /* Last installed GitHub release tag_name */
} StateEntry;

typedef struct {
    StateEntry entries[HUB_MAX_PAYLOADS + 8];
    size_t     count;
} HubState;

void        hub_state_init(HubState *state);
int         hub_state_load(const char *path, HubState *state);
int         hub_state_save(const char *path, const HubState *state);
const char *hub_state_get_tag(const HubState *state, const char *key);
int         hub_state_set_tag(HubState *state, const char *key, const char *tag);

#endif /* HUB_STATE_H */

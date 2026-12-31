// types_policy - which type a recording has and what its upload asks the server
// for. Pure C without ESP-IDF (host-testable).
//
// When the type is not certain, the server is asked to delete the audio: the
// transcript still arrives and the WAV stays on the card.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "types_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

// Raw values of the .inf keys "type", "tag" and "store"; "" = no such key.
typedef struct {
    bool        is_task;    // task_NNNN (only older firmware creates them)
    int         index;
    const char *type;
    const char *tag;
    const char *store;
} type_rec_t;

typedef struct {
    char tag[TYPE_NAME_MAX + 1];    // "" = send no type tag
    bool keep;                      // the server may keep the audio
} upload_policy_t;

// Recorded by a firmware without types: none of the keys, and a task_ or a
// rec_ number below `first` (see types_cfg.h).
bool types_is_legacy(const type_rec_t *r, uint16_t first);

// legacy_keep = the global setting from server.txt, used only for older recordings.
upload_policy_t types_upload_policy(const type_rec_t *r, uint16_t first, bool legacy_keep);

// Type id, 0 = unknown. The type may have been deleted since.
uint16_t types_rec_id(const type_rec_t *r, uint16_t first);

#ifdef __cplusplus
}
#endif

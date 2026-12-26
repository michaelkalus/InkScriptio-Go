// svc_types - recording types chosen by the user: the list on the card
// (/sdcard/types.txt), the selected one (NVS) and the type of each recording.
//
// The list never changes while the device runs: saving it ends with a restart.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types_cfg.h"
#include "types_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

// After svc_store_boot, before the queue and the UI. Creates the list with
// Meeting and Todo when the card has none; meeting_keep = does the server keep
// the audio of Meeting (Todo never does).
void svc_types_boot(bool meeting_keep);

const types_cfg_t *svc_types_cfg(void);
// The list on the card is damaged or unreadable; the default types are used
// and no recording asks the server to keep its audio.
bool svc_types_damaged(void);

rec_type_t svc_types_current(void);
// Selects the next type, NVS first. false = NVS error, nothing changed.
bool svc_types_next(void);

// Writes the list. The caller holds the restart gate and restarts afterwards.
bool svc_types_save(const types_cfg_t *c);

// Reads the card. false = the .inf is damaged or unreadable, do not upload.
bool svc_types_upload_policy(const char *wav_name, bool legacy_keep, upload_policy_t *out);

#define TYPE_OTHER 0    // deleted or unknown type
// Id of an existing type or TYPE_OTHER. The first call for a recording reads
// the card, later ones do not.
uint16_t svc_types_of(const char *wav_name);

// Name to show (reads the card): current name of the type, else the one it was
// recorded with, else a translated general word. The result may point to buf.
const char *svc_types_label(const char *wav_name, char buf[TYPE_NAME_MAX + 1]);

#ifdef __cplusplus
}
#endif

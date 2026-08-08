// tasksync_cfg - ciste parsovani tasks.txt (bez ESP zavislosti, host-testovatelne).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char provider[16];
    char url[128];
    char api_key[96];
    int project_id;
    int tracker_id;
    int custom_field_id;
    int sync_auto;
    int valid;
} tasksync_cfg_t;

// Naparsuje text tasks.txt (radkovy klic=hodnota format, "#" komentare).
// Vraci 0 pri uspechu (out->valid == 1), -1 pri chybe (err naplnen popisem
// bez tajemstvi, err muze byt NULL).
int tasksync_cfg_parse(const char *text, tasksync_cfg_t *out, char *err, size_t errlen);

// FNV-1a fingerprint konfigurace (nad "provider|url|api_key|project_id|
// tracker_id|custom_field_id|sync_auto").
uint32_t tasksync_cfg_fp(const tasksync_cfg_t *c);

#ifdef __cplusplus
}
#endif

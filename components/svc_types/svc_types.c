#include "svc_types.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"

#include "fs_replace.h"
#include "hal_storage.h"
#include "i18n.h"
#include "svc_store.h"

static const char *TAG = "svc_types";

#define TYPES_TXT    HAL_STORAGE_MOUNT_POINT "/types.txt"
#define NVS_NS       "ainoter"
#define KEY_SELECTED "type_id"
#define KEY_NEXT     "type_next"    // copies of next and first, for when
#define KEY_FIRST    "type_first"   // the file gets damaged
#define KEY_OLD_MODE "mode"         // firmware without types: 0 meeting, 1 tasks

// One byte per recording number: 0 = not read yet, 1..TYPES_MAX = index in
// s_cfg + 1, SLOT_OTHER = deleted or unknown type.
#define PER_KIND   10000
#define SLOT_OTHER (TYPES_MAX + 1)

static types_cfg_t s_cfg;           // constant after boot
static bool s_damaged;
static _Atomic uint16_t s_selected;
static uint8_t *s_slots;            // NULL = no memory, always read the card

static uint16_t nvs_u16(const char *key, uint16_t missing)
{
    uint16_t v = missing;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u16(h, key, &v) != ESP_OK) {
            v = missing;
        }
        nvs_close(h);
    }
    return v;
}

static bool nvs_put_u16(const char *key, uint16_t v)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_u16(h, key, v) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

static bool nvs_keep_copy(const types_cfg_t *c)
{
    return (nvs_u16(KEY_NEXT, 0) == c->next || nvs_put_u16(KEY_NEXT, c->next)) &&
           (nvs_u16(KEY_FIRST, 0) == c->first || nvs_put_u16(KEY_FIRST, c->first));
}

static bool write_file(const types_cfg_t *c)
{
    char b[TYPES_TXT_MAX + 1];
    int n = types_format(c, b, sizeof(b));
    // PENDING = the change is safe in types.txt.new, the next start finishes it.
    return n > 0 && fs_replace_commit(TYPES_TXT, b, (size_t)n) != FS_REPLACE_FAILED;
}

static void load(bool meeting_keep)
{
    int max = svc_store_max_index(STORE_KIND_REC);      // -1 none, -2 unreadable card
    uint16_t next_rec = (uint16_t)((max > 0 ? max : 0) + 1);
    char b[TYPES_TXT_MAX + 1];
    int n = fs_replace_recover(TYPES_TXT) ? fs_read_all(TYPES_TXT, b, sizeof(b)) : FS_READ_ERROR;

    if (n >= 0 && types_parse(b, (size_t)n, &s_cfg)) {
        uint16_t next = nvs_u16(KEY_NEXT, 0);
        if (next > s_cfg.next) {
            s_cfg.next = next;
        }
        (void)nvs_keep_copy(&s_cfg);
        return;
    }
    if (n == FS_READ_MISSING && max != -2) {
        types_default(&s_cfg, meeting_keep, false, next_rec);
        uint16_t next = nvs_u16(KEY_NEXT, 0);
        if (next > s_cfg.next) {
            s_cfg.next = next;
        }
        if (nvs_keep_copy(&s_cfg) && write_file(&s_cfg)) {
            ESP_LOGI(TAG, "types.txt created, first=%u", s_cfg.first);
            return;
        }
        ESP_LOGE(TAG, "types.txt could not be created");
    } else {
        ESP_LOGE(TAG, "types.txt is damaged or unreadable - using the default types");
    }
    types_default(&s_cfg, false, false, nvs_u16(KEY_FIRST, next_rec));
    uint16_t next = nvs_u16(KEY_NEXT, 0);
    if (next > s_cfg.next) {
        s_cfg.next = next;
    }
    s_damaged = true;
}

void svc_types_boot(bool meeting_keep)
{
    load(meeting_keep);

    uint16_t id = nvs_u16(KEY_SELECTED, 0);
    if (id == 0) {
        uint8_t mode = 0;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            (void)nvs_get_u8(h, KEY_OLD_MODE, &mode);
            nvs_close(h);
        }
        id = (mode != 0) ? TYPE_ID_TODO : TYPE_ID_MEETING;
    }
    if (types_find(&s_cfg, id) < 0) {
        id = s_cfg.t[0].id;
    }
    atomic_store(&s_selected, id);

    s_slots = heap_caps_calloc(2 * PER_KIND, 1, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "%d types, selected %u (%s)", s_cfg.n, id, svc_types_current().name);
}

const types_cfg_t *svc_types_cfg(void)
{
    return &s_cfg;
}

bool svc_types_damaged(void)
{
    return s_damaged;
}

rec_type_t svc_types_current(void)
{
    int i = types_find(&s_cfg, atomic_load(&s_selected));
    return s_cfg.t[i > 0 ? i : 0];
}

bool svc_types_next(void)
{
    uint16_t id = types_cycle(&s_cfg, atomic_load(&s_selected));
    if (!nvs_put_u16(KEY_SELECTED, id)) {
        ESP_LOGE(TAG, "nvs commit failed - type not changed");
        return false;
    }
    atomic_store(&s_selected, id);
    return true;
}

bool svc_types_save(const types_cfg_t *c)
{
    // Ids first: when the write fails after that, a few ids are just skipped.
    return nvs_keep_copy(c) && write_file(c);
}

// ---------------- Type of a recording ----------------

typedef struct {
    char type[8];
    char tag[TYPE_NAME_MAX + 1];
    char store[4];
} rec_keys_t;

// BAD leaves the keys empty; *r points into *k.
static store_inf_status_t read_rec(const char *wav_name, rec_keys_t *k, type_rec_t *r)
{
    store_id_t id = { 0 };
    store_ext_t ext;
    if (!store_name_parse(wav_name, &id, &ext)) {
        return STORE_INF_BAD;
    }
    const store_inf_field_t f[] = {
        { "type", k->type, sizeof(k->type) },
        { "tag", k->tag, sizeof(k->tag) },
        { "store", k->store, sizeof(k->store) },
    };
    store_inf_status_t st = svc_store_inf_get_many(wav_name, f, sizeof(f) / sizeof(f[0]));
    *r = (type_rec_t){ .is_task = (id.kind == STORE_KIND_TASK), .index = id.index,
                       .type = k->type, .tag = k->tag, .store = k->store };
    return st;
}

bool svc_types_upload_policy(const char *wav_name, bool legacy_keep, upload_policy_t *out)
{
    rec_keys_t k;
    type_rec_t r;
    store_inf_status_t st = read_rec(wav_name, &k, &r);
    if (st == STORE_INF_BAD || st == STORE_INF_IO_ERROR) {
        return false;
    }
    *out = types_upload_policy(&r, s_cfg.first, legacy_keep);
    return true;
}

uint16_t svc_types_of(const char *wav_name)
{
    store_id_t id;
    store_ext_t ext;
    if (!store_name_parse(wav_name, &id, &ext)) {
        return TYPE_OTHER;
    }
    // Two tasks may fill the same byte at once: both write the same value.
    uint8_t *slot = (s_slots != NULL) ? &s_slots[(int)id.kind * PER_KIND + id.index] : NULL;
    uint8_t v = (slot != NULL) ? *slot : 0;
    if (v == 0) {
        rec_keys_t k;
        type_rec_t r;
        store_inf_status_t st = read_rec(wav_name, &k, &r);
        if (st == STORE_INF_IO_ERROR) {
            return TYPE_OTHER;      // unknown now, ask again next time
        }
        int i = (st == STORE_INF_BAD) ? -1 : types_find(&s_cfg, types_rec_id(&r, s_cfg.first));
        v = (i >= 0) ? (uint8_t)(i + 1) : SLOT_OTHER;
        if (slot != NULL) {
            *slot = v;
        }
    }
    return (v == SLOT_OTHER) ? TYPE_OTHER : s_cfg.t[v - 1].id;
}

const char *svc_types_label(const char *wav_name, char buf[TYPE_NAME_MAX + 1])
{
    rec_keys_t k;
    type_rec_t r;
    store_inf_status_t st = read_rec(wav_name, &k, &r);
    const char *name = _("Recording");
    if (st == STORE_INF_OK || st == STORE_INF_MISSING) {
        int i = types_find(&s_cfg, types_rec_id(&r, s_cfg.first));
        if (i >= 0) {
            name = s_cfg.t[i].name;
        } else if (types_name_ok(k.tag)) {
            snprintf(buf, TYPE_NAME_MAX + 1, "%s", k.tag);
            name = buf;
        } else if (types_is_legacy(&r, s_cfg.first)) {
            name = r.is_task ? _("Task") : _("Meeting");
        }
    }
    return name;
}

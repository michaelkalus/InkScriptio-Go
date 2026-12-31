#include "svc_lang.h"

#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"

#include "i18n.h"
#include "lang_policy.h"

static const char *TAG = "svc_lang";

#define NVS_NS        "ainoter"
#define KEY_LANG      "lang"
#define KEY_NEW       "lang_new"        // this device started with firmware that has languages
#define PART_NAME     "lang"            // partitions.csv, tools/make-release.py
#define PART_SUBTYPE  0x40

static bool s_new;      // false also when it is not known: Czech, as before

// An empty namespace does not count: a first start may be interrupted between
// creating it and the first value. Any other answer than "nothing" counts.
static bool namespace_used(const char *name)
{
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, name, NVS_TYPE_ANY, &it);
    nvs_release_iterator(it);
    return err != ESP_ERR_NVS_NOT_FOUND;
}

void svc_lang_first_boot(void)
{
    nvs_handle_t h;
    if (!namespace_used("ainoter") && !namespace_used("wificfg") && !namespace_used("devid")) {
        s_new = true;
        esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
        if (err == ESP_OK) {
            err = nvs_set_u8(h, KEY_NEW, 1);
            if (err == ESP_OK) {
                err = nvs_commit(h);
            }
            nvs_close(h);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "new device not remembered: %s", esp_err_to_name(err));
        }
        return;
    }
    uint8_t v = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        s_new = nvs_get_u8(h, KEY_NEW, &v) == ESP_OK && v == 1;
        nvs_close(h);
    }
}

static void read_stored(char out[LANG_CODE_MAX])
{
    nvs_handle_t h;
    size_t len = LANG_CODE_MAX;
    out[0] = '\0';
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, KEY_LANG, out, &len) != ESP_OK) {
            out[0] = '\0';
        }
        nvs_close(h);
    }
}

static void read_installer(char out[LANG_CODE_MAX])
{
    uint8_t raw[32];
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, PART_SUBTYPE, PART_NAME);
    if (p == NULL || esp_partition_read(p, 0, raw, sizeof(raw)) != ESP_OK ||
        !lang_parse_installer(raw, sizeof(raw), out)) {
        out[0] = '\0';
    }
}

void svc_lang_boot(const char *card)
{
    char stored[LANG_CODE_MAX], installer[LANG_CODE_MAX];
    read_stored(stored);
    read_installer(installer);
    const char *code = lang_initial(card, stored, installer, !s_new);
    i18n_select(code);
    ESP_LOGI(TAG, "language %s (card '%s', stored '%s', installer '%s', %s device)", code,
             card != NULL ? card : "", stored, installer, s_new ? "new" : "used");
}

bool svc_lang_store(const char *code)
{
    const char *known = lang_known(code);
    nvs_handle_t h;
    if (known == NULL || nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_str(h, KEY_LANG, known);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "language not stored: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

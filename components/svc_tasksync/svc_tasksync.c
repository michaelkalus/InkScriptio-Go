// svc_tasksync - runtime nacteni /sdcard/tasks.txt + task_fp baseline (T0d).
// Parsuje se cistym parserem z tasksync_cfg (host-testovatelny), tady jen
// I/O ze SD a NVS fingerprint cache. Provider POST (Redmine ap.) prijde v
// Plan 3/T4 - tady jen priprava (nacteni cfg + detekce zmeny).
#include "svc_tasksync.h"

#include <stdio.h>

#include "esp_log.h"
#include "nvs.h"

#include "hal_storage.h"

static const char *TAG = "svc_tasksync";

#define TASKSYNC_NVS_NS      "ainoter"
#define TASKSYNC_NVS_KEY_FP  "task_fp"

static tasksync_cfg_t s_cfg;
static bool s_cfg_valid = false;

esp_err_t svc_tasksync_init(void)
{
    s_cfg_valid = false;

    char buf[1024];
    FILE *f = fopen(HAL_STORAGE_MOUNT_POINT "/tasks.txt", "r");
    if (f == NULL) {
        ESP_LOGI(TAG, "tasks.txt neni - sync vypnut");
        return ESP_OK;
    }
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    char err[128];
    if (tasksync_cfg_parse(buf, &s_cfg, err, sizeof(err)) != 0) {
        ESP_LOGE(TAG, "tasks.txt nevalidni: %s - sync vypnut", err);   // err bez tajemstvi
        return ESP_OK;
    }
    s_cfg_valid = true;

    uint32_t fp = tasksync_cfg_fp(&s_cfg);
    nvs_handle_t h;
    if (nvs_open(TASKSYNC_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        uint32_t prev = 0;
        esp_err_t r = nvs_get_u32(h, TASKSYNC_NVS_KEY_FP, &prev);
        if (r == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGI(TAG, "task_fp baseline ulozen (first-boot)");   // neinvaliduj markery
        } else if (r == ESP_OK && prev != fp) {
            ESP_LOGI(TAG, "task_fp zmenen - invalidace .snd az v T4");   // hook pro Plan 3
        }
        nvs_set_u32(h, TASKSYNC_NVS_KEY_FP, fp);
        nvs_commit(h);
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "nvs_open selhalo - task_fp baseline neulozen");
    }

    ESP_LOGI(TAG, "tasksync cfg: provider=%s url set, sync=%s",
             s_cfg.provider, s_cfg.sync_auto ? "auto" : "manual");   // NElogovat api_key
    return ESP_OK;
}

bool svc_tasksync_cfg_valid(void)
{
    return s_cfg_valid;
}

const tasksync_cfg_t *svc_tasksync_cfg(void)
{
    return &s_cfg;
}

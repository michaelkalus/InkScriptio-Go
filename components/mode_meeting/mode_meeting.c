#include "mode_meeting.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "svc_inkscriptio.h"
#include "ui.h"

static const char *TAG = "mode_meeting";

#define POLL_INTERVAL_MS  3000
#define POLL_MAX_TRIES    100   // ~5 min pri 3s intervalu
#define MEETING_TAG       "schuzka"   // typ nahravky (identitu zarizeni resi server z klice)

static bool s_ready = false;

esp_err_t mode_meeting_init(void)
{
    svc_inkscriptio_cfg_t cfg;
    if (svc_inkscriptio_load_cfg(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "no /sdcard/server.txt - upload/prepis vypnut");
        s_ready = false;
        return ESP_ERR_NOT_FOUND;
    }
    // Typ nahravky (meeting) jako tag; server.txt tags= to prepise.
    if (cfg.tags[0] == '\0') {
        strlcpy(cfg.tags, MEETING_TAG, sizeof(cfg.tags));
    }
    if (svc_inkscriptio_init(&cfg) != ESP_OK) {
        s_ready = false;
        return ESP_FAIL;
    }
    s_ready = true;
    ESP_LOGI(TAG, "ready (server nakonfigurovany)");
    return ESP_OK;
}

bool mode_meeting_ready(void)
{
    return s_ready;
}

// wav_path -> stejna cesta s priponou .txt
static void transcript_path(const char *wav_path, char *out, size_t len)
{
    strlcpy(out, wav_path, len);
    char *dot = strrchr(out, '.');
    if (dot != NULL) {
        strlcpy(dot, ".txt", len - (dot - out));
    } else {
        strlcat(out, ".txt", len);
    }
}

esp_err_t mode_meeting_process(const char *wav_path)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    ui_set_activity("UPLOAD");
    char job[48] = {0};
    if (svc_inkscriptio_upload(wav_path, NULL, job, sizeof(job)) != ESP_OK) {
        ESP_LOGE(TAG, "upload failed");
        ui_set_activity("ERR UPLOAD");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "uploaded, job=%s", job);

    char txt[64];
    transcript_path(wav_path, txt, sizeof(txt));

    ui_set_activity("PREPIS");
    for (int i = 0; i < POLL_MAX_TRIES; i++) {
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
        svc_transcribe_status_t st = SVC_TRANSCRIBE_UNKNOWN;
        if (svc_inkscriptio_poll(job, &st, txt) != ESP_OK) {
            continue;   // docasna chyba site -> zkus dal
        }
        if (st == SVC_TRANSCRIBE_DONE) {
            ESP_LOGI(TAG, "prepis hotov -> %s", txt);
            ui_set_activity("HOTOVO");
            vTaskDelay(pdMS_TO_TICKS(2000));
            ui_set_activity("");
            return ESP_OK;
        }
        if (st == SVC_TRANSCRIBE_ERROR) {
            ESP_LOGE(TAG, "server hlasi chybu prepisu");
            ui_set_activity("CHYBA");
            return ESP_FAIL;
        }
    }
    ESP_LOGW(TAG, "prepis timeout");
    ui_set_activity("TIMEOUT");
    return ESP_ERR_TIMEOUT;
}

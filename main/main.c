// ai-noter-device - Phase 0 bring-up
//
// Inicializuje HAL vrstvu (displej/LVGL, I2C, tlacitka, IMU, baterie, SD, audio,
// WiFi) a spusti status task. Slouzi k overeni hardwaru na realne desce.
// Rezimy (meeting/notes) pribudou nad touto vrstvou.
//
// Ovladani (Phase 0 test):
//   - dlouhy stisk A (PWR)  = nahravka 5 s -> /sdcard/rec_NNNN.wav
//   - dlouhy stisk B (PLUS) = deep sleep (probuzeni PWR)
//
// Viz roadmap.md a documentation.md.

#include <stdio.h>
#include <dirent.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "hal_display.h"
#include "hal_i2c.h"
#include "hal_input.h"
#include "hal_power.h"
#include "hal_storage.h"
#include "hal_audio.h"
#include "svc_recorder.h"
#include "svc_wifi.h"
#include "ui.h"

static const char *TAG = "main";

static TaskHandle_t s_rec_task = NULL;
static volatile bool s_recording = false;
static bool s_audio_ok = false;

static const char *btn_name(hal_btn_t b)
{
    switch (b) {
    case HAL_BTN_A:    return "A(PWR)";
    case HAL_BTN_B:    return "B(PLUS)";
    case HAL_BTN_BOOT: return "BOOT";
    default:           return "?";
    }
}

static const char *evt_name(hal_btn_evt_t e)
{
    switch (e) {
    case HAL_BTN_EVT_CLICK:  return "click";
    case HAL_BTN_EVT_DOUBLE: return "double";
    case HAL_BTN_EVT_LONG:   return "long";
    default:                 return "?";
    }
}

static void on_button(hal_btn_t btn, hal_btn_evt_t evt, void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "button %s: %s", btn_name(btn), evt_name(evt));

    // Behem nahravani ignoruj akce (nechceme prerusit/korumpovat WAV).
    // on_button je serializovan (jeden button task), takze nastaveni priznaku
    // hned pri spusteni nahravky zavira okno pro soubezny deep sleep.
    if (s_recording) {
        return;
    }
    // Dlouhy stisk A = test nahravky (jen kdyz audio nabehlo).
    if (btn == HAL_BTN_A && evt == HAL_BTN_EVT_LONG && s_rec_task != NULL && s_audio_ok) {
        s_recording = true;
        xTaskNotifyGive(s_rec_task);
    }
    // Dlouhy stisk B = deep sleep (probuzeni PWR).
    if (btn == HAL_BTN_B && evt == HAL_BTN_EVT_LONG) {
        hal_power_deep_sleep();
    }
}

// Najde nejvyssi existujici index rec_NNNN.wav na SD, aby se po restartu
// nezacinalo od 1 a neprepisovaly starsi nahravky.
static int next_rec_index(void)
{
    int max_idx = 0;
    DIR *d = opendir(HAL_STORAGE_MOUNT_POINT);
    if (d != NULL) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            int n = 0;
            if (sscanf(e->d_name, "rec_%d.wav", &n) == 1 && n > max_idx) {
                max_idx = n;
            }
        }
        closedir(d);
    }
    return max_idx + 1;
}

static void rec_task(void *arg)
{
    (void)arg;
    int idx = next_rec_index();
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        // s_recording uz nastavil on_button (zavira okno pro deep sleep).
        char path[48];
        snprintf(path, sizeof(path), "%s/rec_%04d.wav", HAL_STORAGE_MOUNT_POINT, idx++);
        ESP_LOGI(TAG, "recording 5 s -> %s", path);
        ui_show_recording(true);
        svc_recorder_record_wav(path, 5);
        ui_show_recording(false);
        s_recording = false;
    }
}

static void status_task(void *arg)
{
    (void)arg;
    while (true) {
        int pct = hal_power_battery_percent();
        float v = hal_power_battery_voltage();
        bool chg = hal_power_is_charging();

        char ip[16] = "-";
        bool connected = (svc_wifi_state() == SVC_WIFI_CONNECTED);
        svc_wifi_get_ip(ip, sizeof(ip));

        hal_imu_data_t imu;
        if (hal_input_imu_read(&imu)) {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | angle x=%.1f y=%.1f z=%.1f",
                     pct, v, chg, svc_wifi_state(), ip, imu.angle_x, imu.angle_y, imu.angle_z);
        } else {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | IMU not ready",
                     pct, v, chg, svc_wifi_state(), ip);
        }

        ui_set_status(connected, ip, pct, chg);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void)
{
    // Ulozici vrstva (NVS pro konfiguraci)
    hal_storage_nvs_init();

    // Displej + LVGL UI (podsvit az po UI, ať nesviti sum z GRAM)
    ESP_ERROR_CHECK(hal_display_init());
    if (ui_init() != ESP_OK) {
        ESP_LOGE(TAG, "ui_init failed");
    }
    hal_display_backlight_set(80);

    // Sdilena I2C sbernice + IMU + audio kodeky (vse na I2C)
    if (hal_i2c_init() == ESP_OK) {
        hal_input_imu_init();
        s_audio_ok = (hal_audio_init() == ESP_OK);
    }
    if (!s_audio_ok) {
        ESP_LOGW(TAG, "audio init failed - nahravani vypnuto");
    }

    // Tlacitka
    hal_input_buttons_init(on_button, NULL);

    // Napajeni / baterie
    hal_power_init();

    // SD karta (nekriticka - pokracujeme i bez ni)
    hal_storage_sdcard_mount();

    // Tasky spustime PRED (potenc. dlouho blokujicim) WiFi startem, aby displej
    // i nahravani fungovaly hned.
    xTaskCreate(status_task, "status", 4096, NULL, 3, NULL);
    xTaskCreate(rec_task, "rec", 4096, NULL, 4, &s_rec_task);

    ESP_LOGI(TAG, "Phase 0 bring-up done");

    // WiFi: /sdcard/wifi.txt -> NVS -> vychozi SSID -> SoftAP portal
    if (svc_wifi_init() == ESP_OK) {
        svc_wifi_start();
    } else {
        ESP_LOGE(TAG, "svc_wifi_init failed - WiFi vypnuto");
    }
}

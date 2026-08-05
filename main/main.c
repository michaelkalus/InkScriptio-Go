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
#include <string.h>
#include <stdlib.h>         // atof/atoi
#include <dirent.h>
#include <stdbool.h>

#include <strings.h>        // strcasecmp/strncasecmp (case-insensitive parsing)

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
#include "svc_inkscriptio.h"
#include "mode_meeting.h"
#include "ui.h"

static const char *TAG = "main";

static TaskHandle_t s_rec_task = NULL;
static volatile bool s_recording = false;
static bool s_audio_ok = false;

#define REC_MAX_S  (2 * 60 * 60)   // bezpecnostni strop delky nahravky (2 h)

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

    // Dlouhy stisk A = start/stop nahravani (toggle). on_button je serializovan
    // (jeden button task), takze prepnuti priznaku je bezpecne.
    if (btn == HAL_BTN_A && evt == HAL_BTN_EVT_LONG && s_rec_task != NULL && s_audio_ok) {
        if (!s_recording) {
            s_recording = true;             // rec_task zacne nahravat
            xTaskNotifyGive(s_rec_task);
        } else {
            s_recording = false;            // rec_task smycku ukonci a soubor uzavre
        }
        return;
    }
    // Dlouhy stisk B = deep sleep (jen kdyz nenahravame).
    if (btn == HAL_BTN_B && evt == HAL_BTN_EVT_LONG && !s_recording) {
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
            // POZOR: FATFS bez LFN (CONFIG_FATFS_LFN_NONE) vraci 8.3 nazvy
            // VELKYMI pismeny (REC_0001.WAV), takze parsuj case-insensitivne -
            // stejne jako find_pending/has_transcript. Case-sensitive sscanf
            // "rec_%d.wav" tady selhaval -> index se vzdy vracel 1 -> nahravky
            // se pretiraly (rec_0001...) a stary .txt je pak workeru skryl.
            size_t L = strlen(e->d_name);
            if (L > 8 && strncasecmp(e->d_name, "rec_", 4) == 0 &&
                strcasecmp(e->d_name + L - 4, ".wav") == 0) {
                int n = atoi(e->d_name + 4);
                if (n > max_idx) {
                    max_idx = n;
                }
            }
        }
        closedir(d);
    }
    return max_idx + 1;
}

// Orientace displeje: vychozi levak (tlacitka vlevo, text vzhuru spravne).
// Pravak (orientation=right) je 180° flip - cislitelny jen kdyz desku fyzicky
// otocis o 180° (tlacitka na pravou hranu). Prepis pres /sdcard/device.txt.
static bool read_orientation_left(void)
{
    bool left = true;   // vychozi levak
    FILE *f = fopen(HAL_STORAGE_MOUNT_POINT "/device.txt", "r");
    if (f != NULL) {
        char line[64];
        while (fgets(line, sizeof(line), f) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "orientation=", 12) == 0) {
                left = (strcmp(line + 12, "left") == 0);
            }
        }
        fclose(f);
    }
    ESP_LOGI(TAG, "orientation: %s-handed", left ? "left" : "right");
    return left;
}

// Zisk mikrofonu z /sdcard/device.txt (mic_gain=NN). Vraci -1 kdyz nenastaveno
// (pak plati vychozi z hal_audio).
static float read_mic_gain(void)
{
    float g = -1.0f;
    FILE *f = fopen(HAL_STORAGE_MOUNT_POINT "/device.txt", "r");
    if (f != NULL) {
        char line[64];
        while (fgets(line, sizeof(line), f) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "mic_gain=", 9) == 0) {
                g = atof(line + 9);
            }
        }
        fclose(f);
    }
    return g;
}

static void rec_task(void *arg)
{
    (void)arg;
    int idx = next_rec_index();
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // ceka na start (s_recording=true)
        char path[48];
        snprintf(path, sizeof(path), "%s/rec_%04d.wav", HAL_STORAGE_MOUNT_POINT, idx++);
        mode_meeting_set_active(path);   // worker tento soubor preskoci (nahrava se)
        if (svc_recorder_start(path) != ESP_OK) {
            s_recording = false;
            mode_meeting_set_active(NULL);
            ui_show_recording(false, 0);
            continue;
        }
        ui_show_recording(true, 0);
        uint32_t last = 0xFFFFFFFFu;
        while (s_recording) {
            if (svc_recorder_write() != ESP_OK) {
                break;   // chyba SD/audio -> ukonci nahravku
            }
            uint32_t s = svc_recorder_elapsed_s();
            if (s != last) {
                last = s;
                ui_show_recording(true, s);
            }
            if (s >= REC_MAX_S) {
                s_recording = false;   // bezpecnostni strop delky
            }
        }
        svc_recorder_stop();
        s_recording = false;
        ui_show_recording(false, 0);

        // Nahravka hotova -> predej frontu workeru (upload+prepis bezi na pozadi,
        // takze muzes hned nahravat dal).
        mode_meeting_set_active(NULL);
        mode_meeting_notify();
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
        svc_wifi_state_t wst = svc_wifi_state();
        bool connected = (wst == SVC_WIFI_CONNECTED);
        bool portal = (wst == SVC_WIFI_PROVISIONING);
        svc_wifi_get_ip(ip, sizeof(ip));

        hal_imu_data_t imu;
        if (hal_input_imu_read(&imu)) {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | angle x=%.1f y=%.1f z=%.1f",
                     pct, v, chg, svc_wifi_state(), ip, imu.angle_x, imu.angle_y, imu.angle_z);
        } else {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | IMU not ready",
                     pct, v, chg, svc_wifi_state(), ip);
        }

        ui_set_status(connected, portal, ip, SVC_WIFI_AP_SSID, SVC_WIFI_AP_PASS, pct, chg);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void)
{
    // Ulozici vrstva (NVS pro konfiguraci)
    hal_storage_nvs_init();

    // Panel bring-up (podsvit az po ui_init, ať nesviti sum z GRAM)
    ESP_ERROR_CHECK(hal_display_init());

    // SD karta (nekriticka) - mountujeme pred ui_init kvuli nacteni orientace
    hal_storage_sdcard_mount();

    // LVGL UI s orientaci dle /sdcard/device.txt (vychozi levak)
    if (ui_init(read_orientation_left()) != ESP_OK) {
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
    } else {
        float g = read_mic_gain();   // volitelne prepsani z device.txt
        if (g >= 0.0f) {
            hal_audio_set_mic_gain_db(g);
            ESP_LOGI(TAG, "mic gain (device.txt): %.1f dB", g);
        }
    }

    // Tlacitka
    hal_input_buttons_init(on_button, NULL);

    // Napajeni / baterie
    hal_power_init();

    // Meeting rezim: nacti server config + spust background worker (fronta na SD).
    mode_meeting_init();
    mode_meeting_start_worker();

    // Tasky pred (potenc. blokujicim) WiFi startem, aby displej i nahravani jely hned.
    // rec_task uz nedela HTTP (jen nahrava) -> staci mensi stack; upload dela worker.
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

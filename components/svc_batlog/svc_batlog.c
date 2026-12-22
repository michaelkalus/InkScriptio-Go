#include "svc_batlog.h"

#include <stdio.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "batlog_core.h"
#include "hal_storage.h"
#include "svc_time.h"

#define BATLOG_PATH  HAL_STORAGE_MOUNT_POINT "/battery.csv"

static const char *TAG = "svc_batlog";

static SemaphoreHandle_t s_lock = NULL;   // NULL = zaznam vypnuty
static batlog_t s_b;
static int s_mv;                          // posledni vzorek (0 = zadny)
static bool s_charging;
static bool s_screen_off;

// Vola se pod s_lock. Chyba karty je nefatalni.
static void write_line(const char *event)
{
    char when[24];
    if (!svc_time_format_iso(time(NULL), when, sizeof(when))) {
        when[0] = '\0';
    }
    char line[BATLOG_LINE_MAX];
    if (!batlog_format(&s_b, line, sizeof(line), when, event, esp_timer_get_time(),
                       s_mv, s_charging, s_screen_off)) {
        return;
    }
    FILE *f = fopen(BATLOG_PATH, "a");
    if (f == NULL) {
        ESP_LOGW(TAG, "%s nelze otevrit", BATLOG_PATH);
        return;
    }
    bool ok = true;
    if (fseek(f, 0, SEEK_END) == 0 && ftell(f) == 0) {
        ok = fputs(BATLOG_HEADER, f) >= 0;
    }
    ok = fputs(line, f) >= 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        ESP_LOGW(TAG, "zapis do %s selhal", BATLOG_PATH);
    }
}

void svc_batlog_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        ESP_LOGE(TAG, "zamek nelze vytvorit - zaznam baterie vypnuty");
    }
}

void svc_batlog_start(const char *wav_path)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    batlog_begin(&s_b, wav_path, esp_timer_get_time());
    xSemaphoreGive(s_lock);
}

void svc_batlog_sample(float volts, bool charging, bool screen_off)
{
    if (s_lock == NULL || volts <= 0.0f) {
        return;   // 0 = chyba mereni
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_mv = (int)(volts * 1000.0f + 0.5f);
    s_charging = charging;
    s_screen_off = screen_off;
    const char *event = batlog_due(&s_b, esp_timer_get_time());
    if (event != NULL) {
        write_line(event);
    }
    xSemaphoreGive(s_lock);
}

void svc_batlog_stop(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    // Bez radku "start" (nahravka kratsi nez ~2 s) nema konec smysl.
    if (s_b.active && s_b.started) {
        write_line("end");
    }
    s_b.active = false;
    xSemaphoreGive(s_lock);
}

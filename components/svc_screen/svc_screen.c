#include "svc_screen.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "hal_display.h"
#include "rec_screen.h"

#define BACKLIGHT_ON_PCT  80

static const char *TAG = "svc_screen";

// Zamek drzi stav a podsvit pohromade (rozsviceni tlacitkem vs zhasnuti z rec_task).
// NULL = zamek se nepodarilo vytvorit -> displej proste nikdy nezhasina.
static SemaphoreHandle_t s_lock = NULL;
static rec_screen_t s_st;

void svc_screen_init(int rec_off_s, int idle_off_s)
{
    rec_screen_init(&s_st, esp_timer_get_time(), rec_off_s * 1000000LL, idle_off_s * 1000000LL);
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        ESP_LOGE(TAG, "zamek nelze vytvorit - displej nebude zhasinat");
    }
    hal_display_backlight_set(BACKLIGHT_ON_PCT);
}

void svc_screen_rec_start(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.off) {
        hal_display_backlight_set(BACKLIGHT_ON_PCT);
    }
    rec_screen_start(&s_st, esp_timer_get_time());
    xSemaphoreGive(s_lock);
}

void svc_screen_rec_stop(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.off) {
        hal_display_backlight_set(BACKLIGHT_ON_PCT);
    }
    rec_screen_stop(&s_st, esp_timer_get_time());
    xSemaphoreGive(s_lock);
}

void svc_screen_tick(bool hold)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    rec_screen_act_t act = rec_screen_tick(&s_st, esp_timer_get_time(), hold);
    if (act != REC_SCREEN_KEEP) {
        hal_display_backlight_set(act == REC_SCREEN_ON ? BACKLIGHT_ON_PCT : 0);
    }
    xSemaphoreGive(s_lock);
}

bool svc_screen_button(bool is_stop)
{
    if (s_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.off) {
        hal_display_backlight_set(BACKLIGHT_ON_PCT);
    }
    bool swallow = rec_screen_button(&s_st, esp_timer_get_time(), is_stop);
    xSemaphoreGive(s_lock);
    return swallow;
}

void svc_screen_wake(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st.off) {
        hal_display_backlight_set(BACKLIGHT_ON_PCT);
    }
    rec_screen_wake(&s_st, esp_timer_get_time());
    xSemaphoreGive(s_lock);
}

bool svc_screen_is_off(void)
{
    if (s_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool off = s_st.off;
    xSemaphoreGive(s_lock);
    return off;
}

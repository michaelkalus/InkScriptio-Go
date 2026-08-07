#include "svc_time.h"

#include <string.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"

static const char *TAG = "svc_time";

// Cokoli pred timto rokem = nesynchronizovany cas (bogus RTC po bootu).
#define MIN_VALID_YEAR 2024

static void on_time_sync(struct timeval *tv)
{
    (void)tv;
    char iso[24];
    if (svc_time_format_iso(time(NULL), iso, sizeof(iso))) {
        ESP_LOGI(TAG, "SNTP synced: %s", iso);
    } else {
        ESP_LOGI(TAG, "SNTP synced (cas zatim mimo rozsah)");
    }
}

esp_err_t svc_time_init(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = on_time_sync;   // start=true je default z makra
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sntp init failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "SNTP klient spusten (pool.ntp.org)");
    return ESP_OK;
}

bool svc_time_is_valid(void)
{
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    return (tm.tm_year + 1900) >= MIN_VALID_YEAR;
}

bool svc_time_format_iso(time_t t, char *buf, size_t len)
{
    if (buf == NULL || len < 21) {
        return false;
    }
    struct tm tm;
    gmtime_r(&t, &tm);
    if ((tm.tm_year + 1900) < MIN_VALID_YEAR) {
        return false;   // nesynchronizovany / bogus cas -> volajici pole vynecha
    }
    return strftime(buf, len, "%Y-%m-%dT%H:%M:%SZ", &tm) > 0;
}

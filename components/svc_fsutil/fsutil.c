#include "fsutil.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>      // errno, EEXIST
#include <unistd.h>     // fsync, unlink
#include "esp_log.h"

static const char *TAG = "svc_fsutil";

esp_err_t fsutil_write_atomic(const char *final_path, const void *data, size_t len)
{
    if (final_path == NULL || (data == NULL && len > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    char tmp[300];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", final_path);
    if (n <= 0 || n >= (int)sizeof(tmp)) {
        return ESP_ERR_INVALID_ARG;
    }
    FILE *f = fopen(tmp, "wb");
    if (f == NULL) {
        ESP_LOGE(TAG, "fopen('%s') failed", tmp);
        return ESP_FAIL;
    }
    bool ok = (len == 0) || (fwrite(data, 1, len, f) == len);
    if (!ok) {
        ESP_LOGE(TAG, "fwrite('%s') failed", tmp);
    }
    if (ok && fflush(f) != 0) {
        ESP_LOGE(TAG, "fflush('%s') failed", tmp);
        ok = false;
    }
    if (ok && fsync(fileno(f)) < 0) {   // FATFS VFS podporuje fsync
        ESP_LOGE(TAG, "fsync('%s') failed", tmp);
        ok = false;
    }
    if (fclose(f) != 0) {
        ESP_LOGE(TAG, "fclose('%s') failed", tmp);
        ok = false;
    }
    if (!ok) {
        unlink(tmp);
        return ESP_FAIL;
    }
    if (rename(tmp, final_path) != 0) {
        // FATFS rename PRES existujici soubor selze s EEXIST (na rozdil od POSIX,
        // kde atomicky nahrazuje). Jen v tom pripade odstran cil a zkus znovu.
        // Kratke okno mezi unlink a rename, kdy final_path chybi, je bezpecne pro
        // nase pouziti (.job -> re-upload/dedup, .txt/.err -> re-process/retry po
        // pripadnem padu). Jina chyba nez EEXIST (I/O, vytazena karta, plny adresar)
        // = NEmazat cil, radeji selhat nez ztratit posledni platny obsah.
        if (errno != EEXIST) {
            ESP_LOGE(TAG, "rename('%s'->'%s') failed (errno=%d)", tmp, final_path, errno);
            unlink(tmp);
            return ESP_FAIL;
        }
        unlink(final_path);
        if (rename(tmp, final_path) != 0) {
            ESP_LOGE(TAG, "rename retry ('%s'->'%s') failed (errno=%d)", tmp, final_path, errno);
            unlink(tmp);
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

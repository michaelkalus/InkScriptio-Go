#include "fsutil.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>      // errno, EEXIST
#include <unistd.h>     // fsync, unlink
#include "esp_log.h"

static const char *TAG = "svc_fsutil";

esp_err_t fsutil_stream_open(fsutil_stream_t *s, const char *final_path)
{
    if (s == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s->f = NULL;
    s->final_path = final_path;
    s->tmp[0] = '\0';
    s->ok = false;
    if (final_path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    int n = snprintf(s->tmp, sizeof(s->tmp), "%s.tmp", final_path);
    if (n <= 0 || n >= (int)sizeof(s->tmp)) {
        s->tmp[0] = '\0';
        return ESP_ERR_INVALID_ARG;
    }
    s->f = fopen(s->tmp, "wb");
    if (s->f == NULL) {
        ESP_LOGE(TAG, "fopen('%s') failed", s->tmp);
        s->tmp[0] = '\0';   // nic k uklidu
        return ESP_FAIL;
    }
    s->ok = true;
    return ESP_OK;
}

esp_err_t fsutil_stream_write(fsutil_stream_t *s, const void *data, size_t len)
{
    if (s == NULL || s->f == NULL || !s->ok) {
        return ESP_FAIL;
    }
    if (len == 0) {
        return ESP_OK;
    }
    if (data == NULL || fwrite(data, 1, len, s->f) != len) {
        ESP_LOGE(TAG, "fwrite('%s') failed", s->tmp);
        s->ok = false;
        return ESP_FAIL;
    }
    return ESP_OK;
}

void fsutil_stream_abort(fsutil_stream_t *s)
{
    if (s == NULL) {
        return;
    }
    if (s->f != NULL) {
        fclose(s->f);
        s->f = NULL;
    }
    if (s->tmp[0] != '\0') {
        unlink(s->tmp);
        s->tmp[0] = '\0';
    }
    s->ok = false;
}

// Po nepovedenem rename se .tmp NEmaze: na FAT uz s nim cil muze sdilet data a
// smazani by je uvolnilo i cili.
static void keep_tmp(fsutil_stream_t *s)
{
    s->tmp[0] = '\0';
    s->ok = false;
}

esp_err_t fsutil_stream_commit(fsutil_stream_t *s)
{
    if (s == NULL || s->f == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const char *tmp = s->tmp;
    const char *final_path = s->final_path;
    bool ok = s->ok;
    if (ok && fflush(s->f) != 0) {
        ESP_LOGE(TAG, "fflush('%s') failed", tmp);
        ok = false;
    }
    if (ok && fsync(fileno(s->f)) < 0) {   // FATFS VFS podporuje fsync
        ESP_LOGE(TAG, "fsync('%s') failed", tmp);
        ok = false;
    }
    if (fclose(s->f) != 0) {
        ESP_LOGE(TAG, "fclose('%s') failed", tmp);
        ok = false;
    }
    s->f = NULL;
    if (!ok) {
        fsutil_stream_abort(s);   // smaze .tmp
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
            keep_tmp(s);
            return ESP_FAIL;
        }
        unlink(final_path);
        if (rename(tmp, final_path) != 0) {
            ESP_LOGE(TAG, "rename retry ('%s'->'%s') failed (errno=%d)", tmp, final_path, errno);
            keep_tmp(s);
            return ESP_FAIL;
        }
    }
    s->tmp[0] = '\0';   // prejmenovano - abort uz nic nemaze
    s->ok = false;
    return ESP_OK;
}

esp_err_t fsutil_write_atomic(const char *final_path, const void *data, size_t len)
{
    if (final_path == NULL || (data == NULL && len > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    fsutil_stream_t s;
    esp_err_t r = fsutil_stream_open(&s, final_path);
    if (r != ESP_OK) {
        return r;
    }
    if (fsutil_stream_write(&s, data, len) != ESP_OK) {
        fsutil_stream_abort(&s);
        return ESP_FAIL;
    }
    return fsutil_stream_commit(&s);
}

#include "fsutil.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>     // fsync, unlink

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
        return ESP_FAIL;
    }
    bool ok = (len == 0) || (fwrite(data, 1, len, f) == len);
    if (ok) {
        fflush(f);
        fsync(fileno(f));   // FATFS VFS podporuje fsync
    }
    fclose(f);
    if (!ok) {
        unlink(tmp);
        return ESP_FAIL;
    }
    if (rename(tmp, final_path) != 0) {
        unlink(tmp);
        return ESP_FAIL;
    }
    return ESP_OK;
}

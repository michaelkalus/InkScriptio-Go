// svc_fsutil - sdilene souborove utility (atomicky zapis pres tmp+rename).
#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Atomicky zapis: zapise data do "<final_path>.tmp", flush+fsync, pak
// rename na final_path. Pri chybe .tmp smaze a final_path nevznikne.
// Pouzij vsude, kde castecny soubor nesmi vypadat jako hotovy.
esp_err_t fsutil_write_atomic(const char *final_path, const void *data, size_t len);

#ifdef __cplusplus
}
#endif

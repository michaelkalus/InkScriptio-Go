// svc_fsutil - sdilene souborove utility (atomicky zapis pres tmp+rename).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Atomicky zapis: zapise data do "<final_path>.tmp", flush+fsync, pak
// rename na final_path. Pri chybe zapisu .tmp smaze a final_path nevznikne;
// pri chybe rename .tmp zustane (na FAT muze uz sdilet data s cilem).
// Pouzij vsude, kde castecny soubor nesmi vypadat jako hotovy.
esp_err_t fsutil_write_atomic(const char *final_path, const void *data, size_t len);

// Streamovany atomicky zapis (data predem nezname delky po kusech, bez
// bufferu v RAM). Stejna semantika jako fsutil_write_atomic, jen rozdelena:
//   open   -> vytvori/zkrati "<final_path>.tmp"
//   write  -> pripoji kus (0..n krat); chyba je lepiva (commit pak selze)
//   commit -> flush+fsync+close+rename na final_path; pri chybe zapisu .tmp
//             smaze, pri chybe rename ho necha. Po commit (OK i chyba) je handle uzavren - abort netreba.
//   abort  -> zavre a smaze .tmp (final_path se nemeni). Idempotentni, smi se
//             volat i po neuspesnem open nebo po commit (pak nic nedela).
// final_path musi zustat platny do commit/abort (uklada se jen ukazatel).
typedef struct {
    FILE *f;
    const char *final_path;
    char tmp[300];
    bool ok;
} fsutil_stream_t;

esp_err_t fsutil_stream_open(fsutil_stream_t *s, const char *final_path);
esp_err_t fsutil_stream_write(fsutil_stream_t *s, const void *data, size_t len);
esp_err_t fsutil_stream_commit(fsutil_stream_t *s);
void fsutil_stream_abort(fsutil_stream_t *s);

#ifdef __cplusplus
}
#endif

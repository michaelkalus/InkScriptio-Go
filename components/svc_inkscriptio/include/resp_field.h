// resp_field - vytazeni jednoho top-level stringu z kratke JSON odpovedi.
// Ciste C bez ESP-IDF (host-testovatelne). Na rozdil od cJSON funguje i na
// USEKNUTE odpovedi: opakovane nahrani hotove nahravky vraci job_id a za nim
// cely prepis, ktery se do maleho bufferu nevejde.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// true = klic je v top-level objektu a jeho hodnota je string, ktery je v buf
// cely a vejde se do out (vc. NUL). Jinak false a out="" (kdyz cap>0).
// Hodnota s escape sekvenci (\) se odmita - job_id ani kody chyb ji nemaji.
// buf musi byt ukonceny NUL; stejnojmenne klice ve vnorenych objektech se ignoruji.
bool resp_top_string(const char *buf, const char *key, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

// svc_recorder - zaznam audia z hal_audio do WAV souboru (mono 16 kHz 16-bit).
//
// Spojuje hal_audio (mikrofon) a hal_storage (SD karta). Pro meeting mode
// se pouzije k ulozeni nahravky pred uploadem do InkScriptio.
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Nahraje `seconds` sekund do WAV souboru na dane ceste (napr. /sdcard/rec.wav).
// Blokujici. Vyzaduje inicializovany hal_audio a namontovanou SD kartu.
esp_err_t svc_recorder_record_wav(const char *path, int seconds);

#ifdef __cplusplus
}
#endif

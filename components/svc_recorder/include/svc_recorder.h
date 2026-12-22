// svc_recorder - zaznam audia z hal_audio do WAV souboru (mono 16 kHz 16-bit).
//
// Streamovaci API pro start/stop nahravani (delka rizena zvenci, ne pevna).
// Typicke pouziti (v tasku):
//   svc_recorder_start(path);
//   while (nahravam) { svc_recorder_write(); }
//   svc_recorder_stop();
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Otevre WAV soubor + zapise placeholder hlavicku, zahodi stale DMA data.
esp_err_t svc_recorder_start(const char *path);

// Precte jeden blok z mikrofonu a zapise na SD. Blokujici (~128 ms/blok).
// Volat v cyklu dokud nahravame.
esp_err_t svc_recorder_write(void);

// Dopocita velikosti do hlavicky a zavre soubor.
esp_err_t svc_recorder_stop(void);

// Uroven posledniho zapsaneho bloku v dBFS (viz mic_level.h). Volat ze stejneho
// tasku jako svc_recorder_write.
void svc_recorder_level(int *peak_db, int *rms_db);

// Delka aktualni nahravky v sekundach.
uint32_t svc_recorder_elapsed_s(void);

#ifdef __cplusplus
}
#endif

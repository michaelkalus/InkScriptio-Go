// svc_recorder - zaznam audia z hal_audio do WAV souboru (mono 16 kHz 16-bit).
//
// Streamovaci API pro start/stop nahravani (delka rizena zvenci, ne pevna).
// Typicke pouziti (v tasku):
//   svc_recorder_start(path);
//   while (nahravam) { svc_recorder_write(); }
//   svc_recorder_stop();
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Otevre WAV soubor + zapise placeholder hlavicku, zahodi stale DMA data.
esp_err_t svc_recorder_start(const char *path);

// Recording gain in dB (0 = audio unchanged, see rec_gain.h). Call before the
// first recording.
void svc_recorder_set_gain(int db);

// Lower the sound of button clicks (see click_filter.h). Applies from the next
// recording.
void svc_recorder_set_click_filter(bool on);

// A button was just pressed or released. Any task, also when not recording.
void svc_recorder_button_edge(void);

// Precte jeden blok z mikrofonu a zapise na SD. Blokujici (~128 ms/blok).
// Volat v cyklu dokud nahravame.
esp_err_t svc_recorder_write(void);

// Dopocita velikosti do hlavicky a zavre soubor.
esp_err_t svc_recorder_stop(void);

// Level of the last microphone block in dBFS, before the recording gain (see
// mic_level.h). Call from the same task as svc_recorder_write.
void svc_recorder_level(int *peak_db, int *rms_db);

// Delka aktualni nahravky v sekundach.
uint32_t svc_recorder_elapsed_s(void);

#ifdef __cplusplus
}
#endif

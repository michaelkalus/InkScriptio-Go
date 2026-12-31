// hal_audio - I2S + audio kodeky (ES8311 vystup, ES7210 mikrofony)
//
// Piny (overeno z Waveshare BSP): MCLK 8, BCLK 9, LRCK 10, DOUT 12, DIN 11,
// PA_CTRL 7. Vyzaduje inicializovanou hal_i2c (kodeky jsou na sdilene I2C).
//
// Vstup: mono 16 kHz 16-bit PCM (ES7210 bezi jako 4-slot TDM, ctou se data
// kanalu 0). Vystup: mono 16 kHz na reproduktor pres ES8311 + NS4150B.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define HAL_AUDIO_SAMPLE_RATE  16000
#define HAL_AUDIO_BITS         16
#define HAL_AUDIO_CHANNELS     1

// Vychozi zisk mikrofonu (ES7210) v dB. Vyssi = hlasitejsi nahravky, ale
// zesiluje i sum a hrozi clipping. Laditelne pres /sdcard/device.txt (mic_gain=).
#define HAL_AUDIO_DEFAULT_MIC_GAIN_DB  34.5f
#define HAL_AUDIO_BYTES_PER_SEC (HAL_AUDIO_SAMPLE_RATE * HAL_AUDIO_CHANNELS * (HAL_AUDIO_BITS / 8))

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace I2S + kodeku (vyzaduje predem hal_i2c_init()).
esp_err_t hal_audio_init(void);

// Precteni PCM z mikrofonu. Blokujici - naplni cely buffer.
// out_read (volitelne) = pocet skutecne prectenych bajtu.
esp_err_t hal_audio_read(void *buf, size_t bytes, size_t *out_read);

// Kolikrat od startu prisel zvuk driv, nez ho nekdo precetl (blok 15 ms se ztratil).
// Roste i mimo nahravani, vyznam ma jen rozdil behem cteni.
uint32_t hal_audio_overflows(void);

// Prehrani PCM na reproduktor.
esp_err_t hal_audio_write(const void *buf, size_t bytes);

// Zisk mikrofonu v dB (typicky 0-40).
void hal_audio_set_mic_gain_db(float db);

// Hlasitost vystupu 0-100.
void hal_audio_set_speaker_volume(float vol);

#ifdef __cplusplus
}
#endif

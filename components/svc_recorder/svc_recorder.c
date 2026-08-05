#include "svc_recorder.h"
#include "hal_audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "svc_recorder";

#define REC_CHUNK  4096

// Standardni WAV (PCM) hlavicka. ESP32 je little-endian -> primy zapis struktury.
typedef struct __attribute__((packed)) {
    char     riff[4];        // "RIFF"
    uint32_t chunk_size;     // 36 + data_size
    char     wave[4];        // "WAVE"
    char     fmt[4];         // "fmt "
    uint32_t sub1_size;      // 16
    uint16_t fmt_type;       // 1 = PCM
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;      // sample_rate * block_align
    uint16_t block_align;    // channels * bits/8
    uint16_t bits;
    char     data[4];        // "data"
    uint32_t data_size;
} wav_header_t;

_Static_assert(sizeof(wav_header_t) == 44, "WAV header must be 44 bytes");

static wav_header_t wav_header_make(uint32_t data_size)
{
    wav_header_t h = {
        .riff        = { 'R', 'I', 'F', 'F' },
        .chunk_size  = 36 + data_size,
        .wave        = { 'W', 'A', 'V', 'E' },
        .fmt         = { 'f', 'm', 't', ' ' },
        .sub1_size   = 16,
        .fmt_type    = 1,
        .channels    = HAL_AUDIO_CHANNELS,
        .sample_rate = HAL_AUDIO_SAMPLE_RATE,
        .byte_rate   = HAL_AUDIO_BYTES_PER_SEC,
        .block_align = HAL_AUDIO_CHANNELS * (HAL_AUDIO_BITS / 8),
        .bits        = HAL_AUDIO_BITS,
        .data        = { 'd', 'a', 't', 'a' },
        .data_size   = data_size,
    };
    return h;
}

esp_err_t svc_recorder_record_wav(const char *path, int seconds)
{
    if (path == NULL || seconds <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        ESP_LOGE(TAG, "fopen('%s') failed (SD namontovana?)", path);
        return ESP_FAIL;
    }

    // Placeholder hlavicka (sizes doplnime na konci).
    wav_header_t hdr = wav_header_make(0);
    if (fwrite(&hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        ESP_LOGE(TAG, "header write failed");
        fclose(f);
        return ESP_FAIL;
    }

    uint8_t *buf = heap_caps_malloc(REC_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    // Zahod prvni chunk - v DMA ringu jsou stara data z doby pred stiskem.
    size_t discard = 0;
    hal_audio_read(buf, REC_CHUNK, &discard);

    const uint32_t target = (uint32_t)seconds * HAL_AUDIO_BYTES_PER_SEC;
    uint32_t written = 0;
    esp_err_t err = ESP_OK;

    while (written < target) {
        size_t want = target - written;
        if (want > REC_CHUNK) {
            want = REC_CHUNK;
        }
        size_t got = 0;
        err = hal_audio_read(buf, want, &got);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "audio read failed at %u B", (unsigned)written);
            break;
        }
        if (fwrite(buf, 1, got, f) != got) {
            ESP_LOGE(TAG, "SD write failed at %u B", (unsigned)written);
            err = ESP_FAIL;
            break;
        }
        written += got;
    }

    heap_caps_free(buf);

    // Doplneni skutecnych velikosti do hlavicky.
    hdr = wav_header_make(written);
    if (fseek(f, 0, SEEK_SET) != 0 || fwrite(&hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        ESP_LOGE(TAG, "WAV header finalize failed (SD vytazena?)");
        if (err == ESP_OK) {
            err = ESP_FAIL;
        }
    }
    fclose(f);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "WAV '%s' saved: %u B PCM (%.1f s)",
                 path, (unsigned)written, (float)written / HAL_AUDIO_BYTES_PER_SEC);
    } else {
        ESP_LOGW(TAG, "WAV '%s' incomplete: %u B PCM", path, (unsigned)written);
    }
    return err;
}

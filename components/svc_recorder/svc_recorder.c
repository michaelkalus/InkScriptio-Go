#include "svc_recorder.h"
#include "hal_audio.h"

#include <stdio.h>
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

static FILE *s_f = NULL;
static uint8_t *s_buf = NULL;
static uint32_t s_written = 0;
static char s_finalpath[300];
static char s_partpath[300];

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

esp_err_t svc_recorder_start(const char *path)
{
    if (s_f != NULL) {
        return ESP_ERR_INVALID_STATE;   // uz nahravame
    }
    if (path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (snprintf(s_finalpath, sizeof(s_finalpath), "%s", path) >= (int)sizeof(s_finalpath) ||
        snprintf(s_partpath,  sizeof(s_partpath),  "%s.part", path) >= (int)sizeof(s_partpath)) {
        return ESP_ERR_INVALID_ARG;
    }
    s_f = fopen(s_partpath, "wb");
    if (s_f == NULL) {
        ESP_LOGE(TAG, "fopen('%s') failed (SD namontovana?)", s_partpath);
        return ESP_FAIL;
    }
    wav_header_t hdr = wav_header_make(0);
    if (fwrite(&hdr, 1, sizeof(hdr), s_f) != sizeof(hdr)) {
        fclose(s_f);
        s_f = NULL;
        return ESP_FAIL;
    }
    s_buf = heap_caps_malloc(REC_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (s_buf == NULL) {
        fclose(s_f);
        s_f = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_written = 0;

    // Zahod prvni chunk - v DMA ringu jsou stara data z doby pred stiskem.
    size_t discard = 0;
    hal_audio_read(s_buf, REC_CHUNK, &discard);

    ESP_LOGI(TAG, "recording -> %s", s_partpath);
    return ESP_OK;
}

esp_err_t svc_recorder_write(void)
{
    if (s_f == NULL || s_buf == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t got = 0;
    if (hal_audio_read(s_buf, REC_CHUNK, &got) != ESP_OK) {
        return ESP_FAIL;
    }
    if (fwrite(s_buf, 1, got, s_f) != got) {
        ESP_LOGE(TAG, "SD write failed at %u B", (unsigned)s_written);
        return ESP_FAIL;
    }
    s_written += got;
    return ESP_OK;
}

esp_err_t svc_recorder_stop(void)
{
    if (s_f == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    wav_header_t hdr = wav_header_make(s_written);
    if (fseek(s_f, 0, SEEK_SET) != 0 || fwrite(&hdr, 1, sizeof(hdr), s_f) != sizeof(hdr)) {
        ESP_LOGE(TAG, "WAV header finalize failed");
    }
    fclose(s_f);
    s_f = NULL;
    if (s_buf != NULL) {
        heap_caps_free(s_buf);
        s_buf = NULL;
    }
    if (rename(s_partpath, s_finalpath) != 0) {
        ESP_LOGE(TAG, "rename %s -> %s failed", s_partpath, s_finalpath);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "WAV saved: %s (%u B PCM, %.1f s)",
             s_finalpath, (unsigned)s_written, (float)s_written / HAL_AUDIO_BYTES_PER_SEC);
    return ESP_OK;
}

uint32_t svc_recorder_elapsed_s(void)
{
    return s_written / HAL_AUDIO_BYTES_PER_SEC;
}

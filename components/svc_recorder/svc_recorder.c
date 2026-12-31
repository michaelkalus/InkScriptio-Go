#include "svc_recorder.h"
#include "hal_audio.h"
#include "wav_format.h"
#include "mic_level.h"
#include "rec_gain.h"
#include "click_filter.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>         // fsync
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "svc_recorder";

#define REC_CHUNK      4096     // zapis na SD (128 ms)
#define CAP_CHUNK      1024     // cteni z I2S (32 ms; DMA ring ma jen ~90 ms)
#define CAP_DISCARD    4096     // zahozeno na zacatku (stara data v DMA ringu)
#define RING_BYTES     (2 * HAL_AUDIO_BYTES_PER_SEC)    // 2 s v PSRAM
#define SYNC_BYTES     (10 * HAL_AUDIO_BYTES_PER_SEC)   // prubezne ulozeni po 10 s
#define DATA_WAIT_MS   3000     // tak dlouho bez zvuku = chyba

// Zvuk cte samostatny task do kruhoveho bufferu v PSRAM, takze pomala karta
// (zapis, fsync) nezpusobi vypadek. Task, buffer i semafor vzniknou jednou.
static TaskHandle_t s_cap_task = NULL;
static SemaphoreHandle_t s_cap_idle = NULL;     // volny = task necte
static StreamBufferHandle_t s_ring = NULL;
static StaticStreamBuffer_t s_ring_ctl;
static volatile bool s_cap_run = false;
static volatile bool s_cap_err = false;
static volatile uint32_t s_dropped = 0;         // B, ktere se nevesly do bufferu
static int s_gain_db = 0;
static rec_gain_t s_gain;
static volatile uint32_t s_overflow = 0;        // kolikrat se cteni zvuku opozdilo

// Button clicks: the edges wait here for the task that writes the file.
static bool s_click_on = true;                  // setting
static bool s_click_run = false;                // the current recording uses the filter
static int16_t *s_click_mem = NULL;             // PSRAM
static click_filter_t s_click;
static portMUX_TYPE s_edge_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_edge[CLICK_EVENTS];           // positions in samples
static int s_edge_n = 0;
static uint32_t s_cap_pos = 0;                  // samples put into the ring
static int64_t s_cap_us = 0;                    // when the last of them arrived

static FILE *s_f = NULL;
// Pevny buffer: nahravka nesmi zaviset na tom, kolik je zrovna volne pameti
// (a z jake oblasti - radic karty nevidi vsechny, viz hal_storage).
static WORD_ALIGNED_ATTR uint8_t s_buf[REC_CHUNK];
static uint32_t s_written = 0;
static int s_peak_db = MIC_DB_MIN;
static int s_rms_db = MIC_DB_MIN;
static uint32_t s_synced = 0;                   // s_written pri poslednim fsync
static char s_finalpath[300];
static char s_partpath[300];

static void capture_task(void *arg)
{
    (void)arg;
    static uint8_t buf[CAP_CHUNK];
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (int i = 0; i < CAP_DISCARD / CAP_CHUNK && s_cap_run; i++) {
            hal_audio_read(buf, sizeof(buf), NULL);
        }
        uint32_t ovf = hal_audio_overflows();
        while (s_cap_run) {
            if (hal_audio_read(buf, sizeof(buf), NULL) != ESP_OK) {
                s_cap_err = true;
                break;
            }
            // Cely blok, nebo nic - jinak by se rozjely vzorky (16 bit).
            if (xStreamBufferSpacesAvailable(s_ring) < sizeof(buf)) {
                s_dropped += sizeof(buf);
            } else {
                xStreamBufferSend(s_ring, buf, sizeof(buf), 0);
                portENTER_CRITICAL(&s_edge_mux);
                s_cap_pos += sizeof(buf) / sizeof(int16_t);
                s_cap_us = esp_timer_get_time();
                portEXIT_CRITICAL(&s_edge_mux);
            }
        }
        s_overflow = hal_audio_overflows() - ovf;
        xSemaphoreGive(s_cap_idle);
    }
}

static esp_err_t capture_init(void)
{
    if (s_ring == NULL) {
        uint8_t *mem = heap_caps_malloc(RING_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (mem == NULL) {
            return ESP_ERR_NO_MEM;
        }
        s_ring = xStreamBufferCreateStatic(RING_BYTES + 1, REC_CHUNK, mem, &s_ring_ctl);
    }
    if (s_click_mem == NULL) {          // without it clicks just stay in the recording
        s_click_mem = heap_caps_malloc(CLICK_MEM * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_cap_idle == NULL) {
        s_cap_idle = xSemaphoreCreateBinary();
        if (s_cap_idle == NULL) {
            return ESP_ERR_NO_MEM;
        }
        xSemaphoreGive(s_cap_idle);
    }
    // Priorita nad rec_task i LVGL: cteni nesmi cekat.
    if (s_cap_task == NULL &&
        xTaskCreate(capture_task, "rec_cap", 4096, NULL, 6, &s_cap_task) != pdPASS) {
        s_cap_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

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
    esp_err_t err = capture_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nahravaci buffer/task nelze vytvorit");
        return err;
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
    s_written = 0;
    s_synced = 0;
    rec_gain_init(&s_gain, s_gain_db);

    if (xSemaphoreTake(s_cap_idle, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGE(TAG, "cteni zvuku z minule nahravky jeste neskoncilo");
        fclose(s_f);
        s_f = NULL;
        return ESP_ERR_INVALID_STATE;
    }
    xStreamBufferReset(s_ring);
    s_click_run = s_click_on && s_click_mem != NULL;
    if (s_click_run) {
        click_filter_init(&s_click, s_click_mem);
    }
    portENTER_CRITICAL(&s_edge_mux);
    s_edge_n = 0;
    s_cap_pos = 0;
    s_cap_us = esp_timer_get_time();
    portEXIT_CRITICAL(&s_edge_mux);
    s_cap_err = false;
    s_dropped = 0;
    s_cap_run = true;
    xTaskNotifyGive(s_cap_task);

    ESP_LOGI(TAG, "recording -> %s", s_partpath);
    return ESP_OK;
}

void svc_recorder_set_gain(int db)
{
    s_gain_db = db;
}

void svc_recorder_set_click_filter(bool on)
{
    s_click_on = on;
}

void svc_recorder_button_edge(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_edge_mux);
    if (s_cap_run && s_edge_n < CLICK_EVENTS) {
        int64_t ms = (now - s_cap_us) / 1000;
        ms = ms > 100 ? 100 : ms;       // capture is stuck, do not guess further
        s_edge[s_edge_n++] = s_cap_pos + (uint32_t)ms * CLICK_RATE;
    }
    portEXIT_CRITICAL(&s_edge_mux);
}

static esp_err_t write_block(size_t got)
{
    rec_gain_apply(&s_gain, (int16_t *)s_buf, got / sizeof(int16_t));
    if (fwrite(s_buf, 1, got, s_f) != got) {
        ESP_LOGE(TAG, "SD write failed at %u B", (unsigned)s_written);
        return ESP_FAIL;
    }
    s_written += got;
    return ESP_OK;
}

// Writes the finished samples of the click filter. s_buf is the only buffer the
// card driver may get, so the samples go back through it.
static esp_err_t write_finished(bool flush)
{
    size_t n;
    while ((n = click_filter_pop(&s_click, (int16_t *)s_buf, REC_CHUNK / sizeof(int16_t), flush)) > 0) {
        if (write_block(n * sizeof(int16_t)) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

// Takes 'got' bytes from s_buf and overwrites it.
static esp_err_t write_pcm(size_t got)
{
    if (!s_click_run) {
        return write_block(got);
    }
    uint32_t edge[CLICK_EVENTS];
    portENTER_CRITICAL(&s_edge_mux);
    int n = s_edge_n;
    memcpy(edge, s_edge, sizeof(edge));
    s_edge_n = 0;
    portEXIT_CRITICAL(&s_edge_mux);
    click_filter_push(&s_click, (const int16_t *)s_buf, got / sizeof(int16_t));
    for (int i = 0; i < n; i++) {
        click_filter_event(&s_click, edge[i]);
    }
    return write_finished(false);
}

esp_err_t svc_recorder_write(void)
{
    if (s_f == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t got = 0;
    for (int waited = 0; got == 0; waited += 500) {
        if (waited >= DATA_WAIT_MS) {
            ESP_LOGE(TAG, "z mikrofonu nejdou data");
            return ESP_FAIL;
        }
        got = xStreamBufferReceive(s_ring, s_buf, REC_CHUNK, pdMS_TO_TICKS(500));
        if (got == 0 && s_cap_err) {
            ESP_LOGE(TAG, "cteni zvuku selhalo");
            return ESP_FAIL;
        }
    }
    mic_level_measure((const int16_t *)s_buf, got / sizeof(int16_t), &s_peak_db, &s_rms_db);
    if (write_pcm(got) != ESP_OK) {
        return ESP_FAIL;
    }
    // Prubezne ulozeni: bez fsync ma soubor po vypadku napajeni velikost 0.
    // Hlavicka se tu neprepisuje (seek na zacatek a zpet by prochazel celou FAT),
    // dopocita ji po startu wav_rescue.
    if (s_written - s_synced >= SYNC_BYTES) {
        s_synced = s_written;       // i pri chybe zkusit az za dalsich 10 s
        if (fflush(s_f) != 0) {
            ESP_LOGE(TAG, "SD flush failed at %u B", (unsigned)s_written);
            return ESP_FAIL;
        }
        if (fsync(fileno(s_f)) != 0) {
            ESP_LOGW(TAG, "prubezne ulozeni selhalo (%u B)", (unsigned)s_written);
        }
    }
    return ESP_OK;
}

esp_err_t svc_recorder_stop(void)
{
    if (s_f == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    // Zastav cteni a dopis, co jeste ceka v bufferu.
    s_cap_run = false;
    if (xSemaphoreTake(s_cap_idle, pdMS_TO_TICKS(2000)) == pdTRUE) {
        xSemaphoreGive(s_cap_idle);
    } else {
        ESP_LOGE(TAG, "cteni zvuku se nezastavilo");
    }
    size_t got;
    while ((got = xStreamBufferReceive(s_ring, s_buf, REC_CHUNK, 0)) > 0) {
        if (write_pcm(got) != ESP_OK) {
            break;
        }
    }
    if (s_click_run) {
        write_pcm(0);                   // edges reported since the last block
        write_finished(true);           // the last 0.3 s kept back
        ESP_LOGI(TAG, "button clicks lowered: %d", s_click.lowered);
    }
    if (s_overflow > 0) {
        ESP_LOGW(TAG, "cteni zvuku nestihalo, vypadku: %u", (unsigned)s_overflow);
    }
    ESP_LOGI(TAG, "vnitrni pamet: volno %u B, nejvetsi blok %u B, minimum od startu %u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DMA));
    if (s_dropped > 0) {
        ESP_LOGW(TAG, "pomala karta: chybi %u ms zvuku",
                 (unsigned)(s_dropped / (HAL_AUDIO_BYTES_PER_SEC / 1000)));
    }
    wav_header_t hdr = wav_header_make(s_written);
    if (fseek(s_f, 0, SEEK_SET) != 0 || fwrite(&hdr, 1, sizeof(hdr), s_f) != sizeof(hdr)) {
        ESP_LOGE(TAG, "WAV header finalize failed");
    }
    fclose(s_f);
    s_f = NULL;
    if (rename(s_partpath, s_finalpath) != 0) {
        ESP_LOGE(TAG, "rename %s -> %s failed", s_partpath, s_finalpath);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "WAV saved: %s (%u B PCM, %.1f s)",
             s_finalpath, (unsigned)s_written, (float)s_written / HAL_AUDIO_BYTES_PER_SEC);
    return ESP_OK;
}

void svc_recorder_level(int *peak_db, int *rms_db)
{
    *peak_db = s_peak_db;
    *rms_db = s_rms_db;
}

uint32_t svc_recorder_elapsed_s(void)
{
    return s_written / HAL_AUDIO_BYTES_PER_SEC;
}

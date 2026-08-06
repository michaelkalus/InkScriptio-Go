#include "svc_jobs.h"
#include "job_index.h"

#include <string.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"

#include "svc_inkscriptio.h"
#include "ui.h"
#include "fsutil.h"

static const char *TAG = "svc_jobs";

#define POLL_INTERVAL_MS  3000
#define POLL_MAX_TRIES    100   // ~5 min pri 3s intervalu
#define MEETING_TAG       "schuzka"   // typ nahravky (identitu zarizeni resi server z klice)
#define RETRY_DELAY_MS    30000       // po chybe/offline pockej pred dalsim pokusem
#define IDLE_WAIT_MS      60000       // periodicke probuzeni kdyz neni prace

static bool s_ready = false;
static TaskHandle_t s_worker = NULL;
static char s_active[80] = "";        // prave nahravany soubor (worker preskoci)

esp_err_t svc_jobs_init(void)
{
    svc_inkscriptio_cfg_t cfg;
    if (svc_inkscriptio_load_cfg(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "no /sdcard/server.txt - upload/prepis vypnut");
        s_ready = false;
        return ESP_ERR_NOT_FOUND;
    }
    // Typ nahravky (meeting) jako tag; server.txt tags= to prepise.
    if (cfg.tags[0] == '\0') {
        strlcpy(cfg.tags, MEETING_TAG, sizeof(cfg.tags));
    }
    if (svc_inkscriptio_init(&cfg) != ESP_OK) {
        s_ready = false;
        return ESP_FAIL;
    }
    s_ready = true;
    ESP_LOGI(TAG, "ready (server nakonfigurovany)");
    return ESP_OK;
}

bool svc_jobs_ready(void)
{
    return s_ready;
}

// wav_path -> stejna cesta s priponou .txt
static void transcript_path(const char *wav_path, char *out, size_t len)
{
    strlcpy(out, wav_path, len);
    char *dot = strrchr(out, '.');
    if (dot != NULL) {
        strlcpy(dot, ".txt", len - (dot - out));
    } else {
        strlcat(out, ".txt", len);
    }
}

static esp_err_t process_one(const char *wav_path)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    ui_set_activity("UPLOAD");
    char job[48] = {0};
    if (svc_inkscriptio_upload(wav_path, NULL, job, sizeof(job)) != ESP_OK) {
        ESP_LOGE(TAG, "upload failed");
        ui_set_activity("ERR UPLOAD");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "uploaded, job=%s", job);

    char txt[64];
    transcript_path(wav_path, txt, sizeof(txt));

    ui_set_activity("PREPIS");
    for (int i = 0; i < POLL_MAX_TRIES; i++) {
        vTaskDelay(pdMS_TO_TICKS(POLL_INTERVAL_MS));
        svc_transcribe_status_t st = SVC_TRANSCRIBE_UNKNOWN;
        if (svc_inkscriptio_poll(job, &st, txt) != ESP_OK) {
            continue;   // docasna chyba site -> zkus dal
        }
        if (st == SVC_TRANSCRIBE_DONE) {
            ESP_LOGI(TAG, "prepis hotov -> %s", txt);
            ui_set_activity("HOTOVO");
            vTaskDelay(pdMS_TO_TICKS(2000));
            ui_set_activity("");
            return ESP_OK;
        }
        if (st == SVC_TRANSCRIBE_ERROR) {
            ESP_LOGE(TAG, "server hlasi chybu prepisu");
            ui_set_activity("CHYBA");
            // Zapis explicitni .err marker (ne falesny .txt), at se to
            // nezpracovava donekonecna a zaroven to nevypada jako hotovy prepis.
            char err[64];
            snprintf(err, sizeof(err), "%s", txt);
            size_t el = strlen(err);
            if (el > 4) {
                strcpy(err + el - 4, ".err");   // ".txt" -> ".err"
            }
            static const char ERRMSG[] = "[prepis selhal na serveru]\n";
            fsutil_write_atomic(err, ERRMSG, sizeof(ERRMSG) - 1);
            return ESP_OK;   // "vyrizeno" (worker uz to nevezme)
        }
    }
    ESP_LOGW(TAG, "prepis timeout");
    ui_set_activity("TIMEOUT");
    return ESP_ERR_TIMEOUT;   // .txt nevznikl -> worker zkusi pozdeji
}

// ---------------- Background worker (fronta na SD) ----------------

// Ma dany .wav uz vysledek? (prepis .txt hotov, NEBO .err = server selhal)
// ObojI = "vyrizeno", worker soubor uz nevezme.
static bool has_result(const char *wav_name)
{
    char base[300];
    snprintf(base, sizeof(base), "/sdcard/%s", wav_name);
    size_t L = strlen(base);
    if (L <= 4) {
        return false;
    }
    struct stat st;
    strcpy(base + L - 4, ".txt");   // ".wav"/".WAV" -> ".txt"
    if (stat(base, &st) == 0) {
        return true;
    }
    strcpy(base + L - 4, ".err");
    return stat(base, &st) == 0;
}

// Najde nejstarsi .wav bez .txt (mimo prave nahravany). true kdyz neco ceka.
// out/len = nejstarsi cekajici .wav; count = kolik jich ceka celkem.
static bool find_pending(char *out, size_t len, int *count)
{
    if (count != NULL) {
        *count = 0;
    }
    DIR *d = opendir("/sdcard");
    if (d == NULL) {
        ESP_LOGW(TAG, "find_pending: opendir(/sdcard) failed");
        return false;
    }
    char best[300] = "";
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t L = strlen(e->d_name);
        if (L <= 4 || strcasecmp(e->d_name + L - 4, ".wav") != 0) {
            continue;
        }
        char path[300];
        snprintf(path, sizeof(path), "/sdcard/%s", e->d_name);
        // case-insensitive: readdir muze vratit REC_0001.WAV i rec_0001.wav
        // (stare soubory bez LFN vs. nove s LFN), s_active je vzdy male pismem.
        if (strcasecmp(path, s_active) == 0) {
            continue;   // prave se nahrava -> preskoc
        }
        if (has_result(e->d_name)) {
            continue;   // uz prepsano / vyrizeno
        }
        n++;
        // nejstarsi = nejmensi nazev (rec_NNNN roste)
        if (best[0] == '\0' || strcasecmp(e->d_name, best) < 0) {
            strlcpy(best, e->d_name, sizeof(best));
        }
    }
    closedir(d);
    if (count != NULL) {
        *count = n;
    }
    if (best[0] != '\0') {
        snprintf(out, len, "/sdcard/%s", best);
        return true;
    }
    return false;
}

static void worker_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "worker task running (ready=%d)", s_ready);
    while (true) {
        // Nahravani ma prednost - neupload-uj behem nej (omezi soubeh SD/HTTP).
        if (s_active[0] != '\0') {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        char path[300];
        int pending = 0;
        if (s_ready && find_pending(path, sizeof(path), &pending)) {
            ui_set_pending(pending);
            ESP_LOGI(TAG, "worker: zpracovavam %s (%d ceka)", path, pending);
            if (process_one(path) != ESP_OK) {
                // offline / timeout - .txt nevznikl, zkus pozdeji
                ui_set_activity("");
                vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
            }
            // uspech/vyrizeno: smycka rovnou najde dalsi pending
        } else {
            ui_set_pending(pending);   // 0 -> skryje indikator
            // nic k praci -> cekej na notifikaci nebo periodicky
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_WAIT_MS));
        }
    }
}

void svc_jobs_start(void)
{
    if (s_worker == NULL) {
        BaseType_t r = xTaskCreate(worker_task, "transc", 12288, NULL, 3, &s_worker);
        ESP_LOGI(TAG, "worker start: %s (heap %u)",
                 (r == pdPASS) ? "OK" : "FAILED", (unsigned)esp_get_free_heap_size());
    }
}

void svc_jobs_notify(void)
{
    if (s_worker != NULL) {
        xTaskNotifyGive(s_worker);
    }
}

void svc_jobs_set_active(const char *wav_path)
{
    if (wav_path != NULL) {
        strlcpy(s_active, wav_path, sizeof(s_active));
    } else {
        s_active[0] = '\0';
    }
}

// Nejvyssi existujici index pro prefix +1. Vraci -1 kdyz je fronta vycerpana
// (max index uz 9999) - volajici pak nesmi zalozit dalsi (4-cifernik by pretekl).
int svc_jobs_next_index(const char *prefix)
{
    int max_idx = 0;
    DIR *d = opendir("/sdcard");
    if (d != NULL) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            int n = job_index_parse(e->d_name, prefix);
            if (n > max_idx) {
                max_idx = n;
            }
        }
        closedir(d);
    }
    if (max_idx >= 9999) {
        ESP_LOGE(TAG, "index vycerpan pro prefix '%s' (max 9999)", prefix);
        return -1;
    }
    return max_idx + 1;
}

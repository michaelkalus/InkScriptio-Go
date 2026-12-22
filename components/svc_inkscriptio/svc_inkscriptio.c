#include "svc_inkscriptio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>        // strcasecmp
#include <sys/stat.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_tls_errors.h"
#include "cJSON.h"
#include "nvs.h"
#include "svc_time.h"
#include "fsutil.h"
#include "fnv1a.h"
#include "http_err.h"
#include "json_stream.h"
#include "resp_field.h"

static const char *TAG = "svc_inkscriptio";

#define MULTIPART_BOUNDARY  "----ainoterBOUNDARY7MA4YWxkTrZu0gW"
#define HTTP_TIMEOUT_MS     30000
// Kus WAV ctene ze SD a posilane do TLS pri uploadu. Vetsi kus = mene fread
// (vicesektorove cteni) a mene volani do TLS vrstvy; buffer v DMA-capable
// internal RAM (SDMMC cte primo bez bounce), fallback kamkoli.
#define UPLOAD_CHUNK        (16 * 1024)
// Poll odpoved se cte po kusech a streamuje (json_stream -> .txt.tmp na SD),
// v RAM je jen POLL_READ_CHUNK + pevny stav scanneru - delka prepisu neni
// omezena velikosti bufferu (dlouhe ceske schuzky s \uXXXX escapy > 64 KB).
#define POLL_READ_CHUNK     2048
// Pojistka proti runaway odpovedi (plneni SD): max dekodovanych bajtu
// transcriptu. 4 MB UTF-8 ~ desitky hodin reci, realne prepisy jsou radove
// stovky KB. Prekroceni -> tmp smazan, ESP_FAIL (TRANSPORT).
#define POLL_TRANSCRIPT_MAX (4u * 1024u * 1024u)

#define SERVER_FP_NVS_NS    "ainoter"
#define SERVER_FP_NVS_KEY   "server_fp"

static svc_inkscriptio_cfg_t s_cfg;
static bool s_cfg_set = false;
static uint32_t s_server_fp = 0;

// server_fp compare-and-store (first-boot policy stejna jako task_fp v svc_tasksync).
// Invalidace .job/.err na zmenu je hook pro T3 - tady jen detekce + log + ulozeni.
static void server_fp_update(const svc_inkscriptio_cfg_t *cfg)
{
    // "v1|" = verze API. Firmware pro /api/device mel otisk bez ni, takze po
    // upgradu plati .job/.err za zastarale: job_id z te doby API v1 nevyda a
    // .err 4xx mohl vzniknout jen proto, ze stare cesty uz vracely 404.
    char kanon[352];
    snprintf(kanon, sizeof(kanon), "v1|%s|%s|%s|%s",
              cfg->base_url, cfg->token, cfg->device_id, cfg->language);
    uint32_t fp = fsutil_fnv1a_str(kanon);
    s_server_fp = fp;

    nvs_handle_t h;
    if (nvs_open(SERVER_FP_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs_open selhalo - server_fp baseline neulozen");
        return;
    }
    uint32_t prev = 0;
    esp_err_t r = nvs_get_u32(h, SERVER_FP_NVS_KEY, &prev);
    if (r == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "server_fp baseline (first-boot)");   // neinvaliduj markery
    } else if (r == ESP_OK && prev != fp) {
        ESP_LOGI(TAG, "server_fp zmenen - invalidace .job/.err az v T3");
    }
    nvs_set_u32(h, SERVER_FP_NVS_KEY, fp);
    nvs_commit(h);
    nvs_close(h);
}

// ---------------- Konfigurace ----------------

// "true"/"1"/"yes"/"on" (case-insensitive) -> true, jinak false.
static bool cfg_bool(const char *s)
{
    return strcasecmp(s, "true") == 0 || strcasecmp(s, "1") == 0 ||
           strcasecmp(s, "yes") == 0 || strcasecmp(s, "on") == 0;
}

esp_err_t svc_inkscriptio_load_cfg(svc_inkscriptio_cfg_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    FILE *f = fopen("/sdcard/server.txt", "r");
    if (f == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->notify_on_completion = true;   // vychozi ANO (server posle email)
    char line[256];
    while (fgets(line, sizeof(line), f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "url=", 4) == 0) {
            strlcpy(cfg->base_url, line + 4, sizeof(cfg->base_url));
        } else if (strncmp(line, "token=", 6) == 0) {
            strlcpy(cfg->token, line + 6, sizeof(cfg->token));
        } else if (strncmp(line, "device_id=", 10) == 0) {
            strlcpy(cfg->device_id, line + 10, sizeof(cfg->device_id));
        } else if (strncmp(line, "language=", 9) == 0) {
            strlcpy(cfg->language, line + 9, sizeof(cfg->language));
        } else if (strncmp(line, "tags=", 5) == 0) {
            strlcpy(cfg->tags, line + 5, sizeof(cfg->tags));
        } else if (strncmp(line, "notify_on_completion=", 21) == 0) {
            cfg->notify_on_completion = cfg_bool(line + 21);
        } else if (strncmp(line, "delete_after_transcription=", 27) == 0) {
            cfg->delete_after = cfg_bool(line + 27);
        } else if (strncmp(line, "provider=", 9) == 0) {
            // Zatim jen InkScriptio; ostatni hodnoty jsou rezervovane (roadmap).
            cfg->provider = SVC_PROVIDER_INKSCRIPTIO;
        }
    }
    fclose(f);

    // Odstran koncove lomitko z base_url.
    size_t n = strlen(cfg->base_url);
    if (n > 0 && cfg->base_url[n - 1] == '/') {
        cfg->base_url[n - 1] = '\0';
    }
    if (cfg->language[0] == '\0') {
        strlcpy(cfg->language, "cs", sizeof(cfg->language));   // vychozi jazyk
    }
    if (cfg->base_url[0] == '\0') {
        return ESP_ERR_NOT_FOUND;
    }
    // HTTPS-only: token/audio nesmi jit po nezabezpecenem spoji.
    if (strncmp(cfg->base_url, "https://", 8) != 0) {
        ESP_LOGE(TAG, "server url neni https:// - odmitnuto");
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

esp_err_t svc_inkscriptio_init(const svc_inkscriptio_cfg_t *cfg)
{
    if (cfg == NULL || cfg->base_url[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    s_cfg = *cfg;
    if (s_cfg.language[0] == '\0') {
        strlcpy(s_cfg.language, "cs", sizeof(s_cfg.language));   // vychozi jazyk
    }
    // Pozn.: tags nechavame jak prijdou (typ nahravky nastavuje rezim, napr.
    // svc_jobs). Identitu zarizeni pridava server z nazvu API klice.
    s_cfg_set = true;
    // token je tajemstvi -> logujeme jen jeho pritomnost, ne hodnotu
    ESP_LOGI(TAG, "init: provider=%d url=%s lang=%s token=%s", s_cfg.provider,
             s_cfg.base_url, s_cfg.language, s_cfg.token[0] ? "<set>" : "<none>");
    server_fp_update(&s_cfg);
    return ESP_OK;
}

uint32_t svc_inkscriptio_server_fp(void)
{
    return s_server_fp;
}

// ---------------- Pomocne ----------------

static void set_auth_header(esp_http_client_handle_t c)
{
    // KONVENCE: token je tajemstvi -> NIKDY nelogovat jeho hodnotu (jen <set>/<none>).
    char auth[128];
    snprintf(auth, sizeof(auth), "Bearer %s", s_cfg.token);
    esp_http_client_set_header(c, "Authorization", auth);
}

// TLS handshake chyby jsou v rozsahu ESP_ERR_ESP_TLS_BASE.. (esp_tls_errors.h,
// mbedtls/wolfSSL varianty). Cisty transport (DNS/socket/connect) chyby jsou
// mimo tento rozsah.
static bool is_tls_err(esp_err_t err)
{
    return err >= ESP_ERR_ESP_TLS_BASE && err < (ESP_ERR_ESP_TLS_BASE + 0x40);
}

// Ulozi error-class z transport/TLS chyby (kdyz HTTP status jeste neni znamy).
static void set_transport_err_class(svc_err_class_t *err_class, esp_err_t err)
{
    if (err_class != NULL) {
        *err_class = is_tls_err(err) ? SVC_ERRC_TLS : SVC_ERRC_TRANSPORT;
    }
}

// Precte telo odpovedi do buf (max cap-1 B + NUL). Vraci false pri chybe cteni
// (timeout, spadle spojeni); delsi telo se tise usekne a chyba to neni.
static bool read_body(esp_http_client_handle_t c, char *buf, size_t cap)
{
    size_t got = 0;
    bool ok = true;
    while (got < cap - 1) {
        int n = esp_http_client_read(c, buf + got, (int)(cap - 1 - got));
        if (n <= 0) {
            ok = (n == 0) && esp_http_client_is_complete_data_received(c);
            break;
        }
        got += (size_t)n;
    }
    buf[got] = '\0';
    return ok;
}

// Error-class odpovedi vc. rozliseni podle pole "error". U 403/409 na nem
// zalezi, jestli je chyba docasna - kdyz telo nedoslo cele, nehadat 4xx.
static svc_err_class_t response_class(int code, const char *body, bool body_ok)
{
    char error[40];
    bool has = resp_top_string(body, "error", error, sizeof(error));
    if (!has && !body_ok && (code == 403 || code == 409)) {
        return SVC_ERRC_TRANSPORT;
    }
    return http_err_class_ex(code, has ? error : NULL);
}

// ---------------- Ping ----------------

esp_err_t svc_inkscriptio_ping(svc_err_class_t *err_class)
{
    if (err_class != NULL) {
        *err_class = SVC_ERRC_TRANSPORT;
    }
    if (!s_cfg_set) {
        return ESP_ERR_INVALID_STATE;
    }
    char url[192];
    snprintf(url, sizeof(url), "%s/api/v1/me", s_cfg.base_url);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    if (c == NULL) {
        return ESP_FAIL;
    }
    set_auth_header(c);
    char body[256] = {0};
    bool body_ok = false;
    int code = -1;
    esp_err_t err = esp_http_client_open(c, 0);
    if (err != ESP_OK) {
        set_transport_err_class(err_class, err);
    } else if (esp_http_client_fetch_headers(c) >= 0) {
        code = esp_http_client_get_status_code(c);
        body_ok = read_body(c, body, sizeof(body));
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ping failed: %s", esp_err_to_name(err));
        return err;
    }
    if (err_class != NULL) {
        *err_class = response_class(code, body, body_ok);
    }
    ESP_LOGI(TAG, "ping: HTTP %d", code);
    return (code == 200) ? ESP_OK : ESP_FAIL;
}

// ---------------- Upload ----------------

esp_err_t svc_inkscriptio_upload(const char *wav_path, const char *title,
                                 const char *extra_tag,
                                 char *job_id, size_t job_id_len,
                                 svc_err_class_t *err_class)
{
    if (err_class != NULL) {
        *err_class = SVC_ERRC_NONE;
    }
    if (!s_cfg_set) {
        return ESP_ERR_INVALID_STATE;
    }
    struct stat st;
    if (stat(wav_path, &st) != 0) {
        ESP_LOGE(TAG, "stat('%s') failed", wav_path);
        return ESP_FAIL;
    }
    long fsize = st.st_size;
    FILE *f = fopen(wav_path, "rb");
    if (f == NULL) {
        return ESP_FAIL;
    }
    const char *fname = strrchr(wav_path, '/');
    fname = (fname != NULL) ? fname + 1 : wav_path;

    // recording_id = zaklad nazvu souboru bez pripony (stabilni, unikatni per
    // device -> server ho muze pouzit jako volitelny idempotency key).
    char rec_id[40];
    strlcpy(rec_id, fname, sizeof(rec_id));
    char *rdot = strrchr(rec_id, '.');
    if (rdot != NULL) {
        *rdot = '\0';
    }

    // meta JSON pres cJSON (spravny escaping vsech retezcu; duration z velikosti
    // PCM: (fsize-44)/32000 B/s). Nahrazuje rucni snprintf (escaping + mn-overflow).
    long dur = (fsize > 44) ? (fsize - 44) / 32000 : 0;
    cJSON *mj = cJSON_CreateObject();
    if (mj == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(mj, "device_id", s_cfg.device_id);
    cJSON_AddStringToObject(mj, "recording_id", rec_id);
    cJSON_AddNumberToObject(mj, "duration_s", (double)dur);
    cJSON_AddNumberToObject(mj, "sample_rate", 16000);
    cJSON_AddNumberToObject(mj, "channels", 1);
    cJSON_AddStringToObject(mj, "codec", "wav_pcm_s16le");
    cJSON_AddStringToObject(mj, "language", s_cfg.language);
    // started_at = cas nahravky z mtime WAV (uz mame ze stat vyse). Vynech kdyz
    // cas nebyl synced (bogus/pred SNTP) -> server pouzije cas prijmu.
    char started[24];
    if (svc_time_format_iso(st.st_mtime, started, sizeof(started))) {
        cJSON_AddStringToObject(mj, "started_at", started);
    }
    cJSON_AddBoolToObject(mj, "notify_on_completion", s_cfg.notify_on_completion);
    cJSON_AddBoolToObject(mj, "delete_after_transcription", s_cfg.delete_after);
    if (title != NULL && title[0] != '\0') {
        cJSON_AddStringToObject(mj, "title", title);
    }
    // tags: CSV "a,b" -> ["a","b"] (kazdy tag escapovan zvlast)
    cJSON *tags = cJSON_AddArrayToObject(mj, "tags");
    if (tags != NULL) {
        const char *p = s_cfg.tags;
        while (*p != '\0') {
            const char *start = p;
            while (*p != '\0' && *p != ',') {
                p++;
            }
            size_t tlen = (size_t)(p - start);
            if (tlen > 0) {
                char tag[64];
                if (tlen >= sizeof(tag)) {
                    tlen = sizeof(tag) - 1;
                }
                memcpy(tag, start, tlen);
                tag[tlen] = '\0';
                cJSON_AddItemToArray(tags, cJSON_CreateString(tag));
            }
            if (*p == ',') {
                p++;
            }
        }
        // extra_tag: navic k globalnim tags (napr. "ukol" z Task 8). Volitelny.
        if (extra_tag != NULL && extra_tag[0] != '\0') {
            cJSON_AddItemToArray(tags, cJSON_CreateString(extra_tag));
        }
    }
    char *meta = cJSON_PrintUnformatted(mj);
    cJSON_Delete(mj);
    if (meta == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    char pre[768];
    int pre_len = snprintf(pre, sizeof(pre),
        "--" MULTIPART_BOUNDARY "\r\n"
        "Content-Disposition: form-data; name=\"meta\"\r\n"
        "Content-Type: application/json\r\n\r\n%s\r\n"
        "--" MULTIPART_BOUNDARY "\r\n"
        "Content-Disposition: form-data; name=\"audio\"; filename=\"%s\"\r\n"
        "Content-Type: audio/wav\r\n\r\n",
        meta, fname);
    cJSON_free(meta);   // meta uz je zkopirovan v pre
    if (pre_len < 0 || pre_len >= (int)sizeof(pre)) {
        ESP_LOGE(TAG, "meta/pre prilis velke (%d B), upload zrusen", pre_len);
        fclose(f);
        return ESP_FAIL;
    }
    char epi[64];
    int epi_len = snprintf(epi, sizeof(epi), "\r\n--" MULTIPART_BOUNDARY "--\r\n");
    int content_len = pre_len + (int)fsize + epi_len;

    char url[192];
    snprintf(url, sizeof(url), "%s/api/v1/recordings", s_cfg.base_url);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_POST,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    uint8_t *buf = heap_caps_malloc(UPLOAD_CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (buf == NULL) {
        buf = heap_caps_malloc(UPLOAD_CHUNK, MALLOC_CAP_DEFAULT);
    }
    if (buf == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    if (c == NULL) {
        fclose(f);
        free(buf);
        return ESP_ERR_NO_MEM;
    }
    set_auth_header(c);
    esp_http_client_set_header(c, "Content-Type",
                               "multipart/form-data; boundary=" MULTIPART_BOUNDARY);

    // Mereni propustnosti uploadu (open = TCP+TLS handshake, send = telo).
    int64_t t_open = esp_timer_get_time();
    esp_err_t err = esp_http_client_open(c, content_len);
    int64_t t_send = esp_timer_get_time();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "http open failed: %s", esp_err_to_name(err));
        // Diagnostika: selhani handshake byva nedostatek souvisle interni RAM.
        ESP_LOGW(TAG, "heap: int free %u, nejvetsi blok %u, spiram free %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        set_transport_err_class(err_class, err);
        fclose(f);
        free(buf);
        esp_http_client_cleanup(c);
        return err;
    }

    bool write_failed = (esp_http_client_write(c, pre, pre_len) != pre_len);
    size_t n;
    while (!write_failed && (n = fread(buf, 1, UPLOAD_CHUNK, f)) > 0) {
        // != n (ne < 0): write vraci 0 pri timeoutu -> jinak by se tise
        // preskocil zbytek souboru a server dostal useknute telo.
        if (esp_http_client_write(c, (const char *)buf, (int)n) != (int)n) {
            write_failed = true;
        }
    }
    if (ferror(f)) {
        ESP_LOGE(TAG, "upload: chyba cteni WAV ze SD");
        err = ESP_FAIL;   // telo je kratsi nez Content-Length -> neposilat konec
    }
    fclose(f);
    free(buf);
    if (err == ESP_OK && !write_failed) {
        write_failed = (esp_http_client_write(c, epi, epi_len) != epi_len);
    }

    int64_t t_sent = esp_timer_get_time();
    if (err == ESP_OK && !write_failed) {
        int64_t send_us = t_sent - t_send;
        ESP_LOGI(TAG, "upload: %d B, open %lld ms, send %lld ms (%lld KB/s)",
                 content_len, (t_send - t_open) / 1000, send_us / 1000,
                 send_us > 0 ? ((int64_t)content_len * 1000000 / send_us) / 1024 : 0);
    }

    char resp[512] = {0};
    int code = -1;
    bool body_ok = false;
    if (err == ESP_OK) {
        // I po neuspesnem zapisu: server mohl odmitnout (429/403/413) driv, nez
        // precetl cele telo, a odpoved uz ceka na spojeni.
        if (esp_http_client_fetch_headers(c) >= 0) {
            code = esp_http_client_get_status_code(c);
            body_ok = read_body(c, resp, sizeof(resp));
        }
        if (write_failed && code < 400) {
            err = ESP_FAIL;   // telo neodeslo cele a odmitnuti to neni
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);

    if (err != ESP_OK) {
        set_transport_err_class(err_class, err);
        return err;
    }
    // Error-class dle HTTP statusu (sec 5.1) - vzdy, bez ohledu na 2xx/4xx/5xx.
    if (err_class != NULL) {
        *err_class = response_class(code, resp, body_ok);
    }
    if (code < 200 || code >= 300) {
        // 401/403: telo (i hlavicky) muze nest tajemstvi/detaily o auth -> nelogovat
        // vubec. Ostatni ne-2xx: telo omezene na ~200 B (bez auth hlavicek).
        if (code == 401 || code == 403) {
            ESP_LOGE(TAG, "upload auth chyba %d (telo redigovano)", code);
        } else {
            ESP_LOGE(TAG, "upload http %d, telo (max 200B): %.200s", code, resp);
        }
        return ESP_FAIL;
    }

    // job_id se cte i z useknute odpovedi: opakovane nahrani hotove nahravky
    // vraci 200 s celym prepisem, do resp se vejde jen zacatek (job_id je prvni).
    if (job_id == NULL || !resp_top_string(resp, "job_id", job_id, job_id_len) ||
        job_id[0] == '\0') {
        ESP_LOGE(TAG, "upload: chybi/prazdne/prilis dlouhe job_id v odpovedi");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "upload OK, job_id=%s", job_id);
    return ESP_OK;
}

// ---------------- Poll ----------------

static svc_transcribe_status_t status_from_str(const char *s)
{
    if (s == NULL)                       return SVC_TRANSCRIBE_UNKNOWN;
    if (strcmp(s, "queued") == 0)        return SVC_TRANSCRIBE_QUEUED;
    if (strcmp(s, "processing") == 0)    return SVC_TRANSCRIBE_PROCESSING;
    if (strcmp(s, "done") == 0)          return SVC_TRANSCRIBE_DONE;
    if (strcmp(s, "error") == 0)         return SVC_TRANSCRIBE_ERROR;
    return SVC_TRANSCRIBE_UNKNOWN;
}


// Stav streamovaneho pollu (jeden malloc, zadny velky buffer).
typedef struct {
    json_stream_t js;
    fsutil_stream_t fs;
    const char *path;       // NULL = jen scan, bez zapisu
    bool opened;            // fs otevren (.tmp existuje)
    bool write_failed;      // lokalni zapis selhal (lepive) -> SVC_ERRC_WRITE
    bool too_big;           // prekrocen POLL_TRANSCRIPT_MAX
    size_t written;         // dekodovane bajty transcriptu
    char rbuf[POLL_READ_CHUNK];
} poll_io_t;

// Callback json_stream: dekodovany kus transcriptu -> .txt.tmp.
// Transcript se streamuje DRIV, nez je znam status (poradi klicu neni dane);
// o commit/abort se rozhodne az po uplnem parse. Chyba zapisu se jen zapamatuje
// a zbytek odpovedi se dal parsuje (status je potreba pro semantiku WRITE).
static int poll_on_transcript(void *user, const char *buf, size_t n)
{
    poll_io_t *io = user;
    if (n > POLL_TRANSCRIPT_MAX - io->written) {
        io->too_big = true;
        return -1;   // zastavi scanner -> ESP_FAIL
    }
    io->written += n;
    if (io->path == NULL || io->write_failed) {
        return 0;
    }
    if (!io->opened) {
        if (fsutil_stream_open(&io->fs, io->path) != ESP_OK) {
            io->write_failed = true;
            return 0;
        }
        io->opened = true;
    }
    if (fsutil_stream_write(&io->fs, buf, n) != ESP_OK) {
        io->write_failed = true;
        fsutil_stream_abort(&io->fs);
        io->opened = false;
    }
    return 0;
}

esp_err_t svc_inkscriptio_poll(const char *job_id, svc_transcribe_status_t *status,
                               const char *transcript_out_path,
                               svc_err_class_t *err_class)
{
    if (err_class != NULL) {
        *err_class = SVC_ERRC_NONE;
    }
    if (!s_cfg_set || job_id == NULL || status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *status = SVC_TRANSCRIBE_UNKNOWN;

    poll_io_t *io = calloc(1, sizeof(*io));
    if (io == NULL) {
        return ESP_ERR_NO_MEM;
    }
    io->path = transcript_out_path;
    json_stream_init(&io->js, poll_on_transcript, io);

    char url[224];
    snprintf(url, sizeof(url), "%s/api/v1/jobs/%s", s_cfg.base_url, job_id);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    if (c == NULL) {
        free(io);
        if (err_class != NULL) {
            *err_class = SVC_ERRC_TRANSPORT;
        }
        return ESP_FAIL;
    }
    set_auth_header(c);

    esp_err_t err = esp_http_client_open(c, 0);
    int code = -1;
    bool read_err = false;             // transport chyba pri cteni tela
    json_stream_rc_t jrc = JSON_STREAM_OK;
    bool complete = true;
    svc_err_class_t ec = SVC_ERRC_TRANSPORT;
    if (err == ESP_OK) {
        if (esp_http_client_fetch_headers(c) >= 0) {
            code = esp_http_client_get_status_code(c);
        }
        // Ne-2xx: z tela jen pole "error" (docasne vypnute API vs. bezna 4xx).
        if (code < 200 || code >= 300) {
            char body[256] = {0};
            bool body_ok = (code > 0) && read_body(c, body, sizeof(body));
            ec = response_class(code, body, body_ok);
        } else {
            ec = SVC_ERRC_NONE;
        }
        if (code >= 200 && code < 300) {
            for (;;) {
                int n = esp_http_client_read(c, io->rbuf, sizeof(io->rbuf));
                if (n == 0) {
                    break;   // konec tela (Content-Length / posledni chunk / FIN)
                }
                if (n < 0) {
                    read_err = true;   // ESP_FAIL / -ESP_ERR_HTTP_EAGAIN (timeout)
                    break;
                }
                jrc = json_stream_feed(&io->js, io->rbuf, (size_t)n);
                if (jrc != JSON_STREAM_OK) {
                    break;
                }
            }
            if (!read_err && jrc == JSON_STREAM_OK) {
                jrc = json_stream_finish(&io->js);
            }
            complete = esp_http_client_is_complete_data_received(c);
        }
    } else {
        code = esp_http_client_get_status_code(c);
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);

    esp_err_t ret = ESP_FAIL;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "poll failed (err=%s, HTTP %d)", esp_err_to_name(err), code);
        set_transport_err_class(err_class, err);
        goto out;
    }
    // Error-class dle HTTP statusu (sec 5.1) - vzdy, bez ohledu na 2xx/4xx/5xx.
    if (err_class != NULL) {
        *err_class = ec;
    }
    if (code < 200 || code >= 300) {
        ESP_LOGW(TAG, "poll failed (HTTP %d)", code);
        goto out;
    }
    // Useknute / poskozene telo: rozhoduje uplny parse (objekt cisty uzavren).
    // is_complete_data_received je jen diagnostika (JSON muze byt cely i bez
    // korektne ukonceneho chunked/Content-Length ramce a naopak).
    if (read_err || jrc != JSON_STREAM_OK) {
        if (io->too_big) {
            ESP_LOGE(TAG, "poll: transcript > %u B - zahozeno", (unsigned)POLL_TRANSCRIPT_MAX);
        } else {
            ESP_LOGW(TAG, "poll: telo neuplne/neplatne (read_err=%d json=%d complete=%d, %u B transcriptu)",
                     read_err, (int)jrc, complete, (unsigned)io->written);
        }
        if (err_class != NULL) {
            *err_class = SVC_ERRC_TRANSPORT;
        }
        goto out;
    }
    if (!complete) {
        ESP_LOGW(TAG, "poll: JSON cely, ale HTTP ramec neuplny - pokracuji");
    }

    *status = status_from_str(json_stream_status(&io->js));
    ret = ESP_OK;

    // Ulozeni prepisu na SD, kdyz je hotovo (i prazdny "" -> 0B .txt je validni).
    if (*status == SVC_TRANSCRIBE_DONE && io->path != NULL &&
        json_stream_transcript_is_string(&io->js)) {
        if (!io->write_failed && !io->opened) {   // prazdny transcript: zadny kus
            if (fsutil_stream_open(&io->fs, io->path) == ESP_OK) {
                io->opened = true;
            } else {
                io->write_failed = true;
            }
        }
        if (!io->write_failed) {
            io->opened = false;   // commit handle uzavre (OK i chyba)
            if (fsutil_stream_commit(&io->fs) != ESP_OK) {
                io->write_failed = true;
            }
        }
        if (io->write_failed) {
            ESP_LOGE(TAG, "cannot write transcript to %s", io->path);
            if (err_class != NULL) {
                *err_class = SVC_ERRC_WRITE;
            }
        } else {
            ESP_LOGI(TAG, "transcript saved -> %s (%u B)", io->path, (unsigned)io->written);
        }
    }

out:
    if (io->opened) {
        fsutil_stream_abort(&io->fs);   // status != done / chyba -> tmp pryc
    }
    free(io);
    return ret;
}

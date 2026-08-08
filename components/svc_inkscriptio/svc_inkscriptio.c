#include "svc_inkscriptio.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>        // strcasecmp
#include <sys/stat.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_tls_errors.h"
#include "cJSON.h"
#include "nvs.h"
#include "svc_time.h"
#include "fsutil.h"
#include "fnv1a.h"
#include "http_err.h"

static const char *TAG = "svc_inkscriptio";

#define MULTIPART_BOUNDARY  "----ainoterBOUNDARY7MA4YWxkTrZu0gW"
#define HTTP_TIMEOUT_MS     30000
// Strop odpovedi pri pollu (transcript se cte do PSRAM, pak zapise na SD).
#define POLL_RESP_CAP       (64 * 1024)

#define SERVER_FP_NVS_NS    "ainoter"
#define SERVER_FP_NVS_KEY   "server_fp"

static svc_inkscriptio_cfg_t s_cfg;
static bool s_cfg_set = false;
static uint32_t s_server_fp = 0;

// server_fp compare-and-store (first-boot policy stejna jako task_fp v svc_tasksync).
// Invalidace .job/.err na zmenu je hook pro T3 - tady jen detekce + log + ulozeni.
static void server_fp_update(const svc_inkscriptio_cfg_t *cfg)
{
    char kanon[352];
    snprintf(kanon, sizeof(kanon), "%s|%s|%s|%s",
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

// ---------------- Ping ----------------

esp_err_t svc_inkscriptio_ping(void)
{
    if (!s_cfg_set) {
        return ESP_ERR_INVALID_STATE;
    }
    char url[192];
    snprintf(url, sizeof(url), "%s/api/device/ping", s_cfg.base_url);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    set_auth_header(c);
    esp_err_t err = esp_http_client_perform(c);
    int code = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ping failed: %s", esp_err_to_name(err));
        return err;
    }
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
    snprintf(url, sizeof(url), "%s/api/device/recordings", s_cfg.base_url);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_POST,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    set_auth_header(c);
    esp_http_client_set_header(c, "Content-Type",
                               "multipart/form-data; boundary=" MULTIPART_BOUNDARY);

    esp_err_t err = esp_http_client_open(c, content_len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "http open failed: %s", esp_err_to_name(err));
        set_transport_err_class(err_class, err);
        fclose(f);
        esp_http_client_cleanup(c);
        return err;
    }

    esp_http_client_write(c, pre, pre_len);
    uint8_t buf[2048];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (esp_http_client_write(c, (const char *)buf, n) < 0) {
            err = ESP_FAIL;
            break;
        }
    }
    fclose(f);
    if (err == ESP_OK) {
        esp_http_client_write(c, epi, epi_len);
    }

    char resp[512] = {0};
    int code = -1;
    if (err == ESP_OK) {
        esp_http_client_fetch_headers(c);
        code = esp_http_client_get_status_code(c);
        esp_http_client_read_response(c, resp, sizeof(resp) - 1);
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);

    if (err != ESP_OK) {
        set_transport_err_class(err_class, err);
        return err;
    }
    // Error-class dle HTTP statusu (sec 5.1) - vzdy, bez ohledu na 2xx/4xx/5xx.
    if (err_class != NULL) {
        *err_class = http_err_class(code);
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

    // vytazeni job_id z odpovedi
    cJSON *j = cJSON_Parse(resp);
    if (j == NULL) {
        return ESP_FAIL;
    }
    esp_err_t ret = ESP_FAIL;
    cJSON *jid = cJSON_GetObjectItem(j, "job_id");
    if (cJSON_IsString(jid) && jid->valuestring != NULL &&
        jid->valuestring[0] != '\0' && job_id != NULL && job_id_len > 0) {
        size_t src_len = strlcpy(job_id, jid->valuestring, job_id_len);
        if (src_len < job_id_len) {
            ret = ESP_OK;   // job_id se veslo cele
        } else {
            // tiche zkraceni by dalo poskozene ID -> radeji chyba, ne ESP_OK
            ESP_LOGE(TAG, "job_id truncated (%u >= buf %u)",
                     (unsigned)src_len, (unsigned)job_id_len);
            job_id[0] = '\0';
            ret = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "upload: chybi/prazdne job_id v odpovedi");
    }
    cJSON_Delete(j);
    ESP_LOGI(TAG, "upload OK, job_id=%s", (ret == ESP_OK) ? job_id : "?");
    return ret;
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

    char url[224];
    snprintf(url, sizeof(url), "%s/api/device/recordings/%s", s_cfg.base_url, job_id);
    esp_http_client_config_t hc = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    set_auth_header(c);

    // Odpoved (vc. transcriptu) muze byt velka -> buffer v PSRAM.
    char *resp = heap_caps_malloc(POLL_RESP_CAP, MALLOC_CAP_SPIRAM);
    if (resp == NULL) {
        resp = heap_caps_malloc(POLL_RESP_CAP, MALLOC_CAP_DEFAULT);
    }
    if (resp == NULL) {
        esp_http_client_cleanup(c);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_http_client_open(c, 0);
    int read_len = 0;
    if (err == ESP_OK) {
        esp_http_client_fetch_headers(c);
        read_len = esp_http_client_read_response(c, resp, POLL_RESP_CAP - 1);
        if (read_len >= 0) {
            resp[read_len] = '\0';
        }
    }
    int code = esp_http_client_get_status_code(c);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "poll failed (err=%s, HTTP %d)", esp_err_to_name(err), code);
        set_transport_err_class(err_class, err);
        free(resp);
        return ESP_FAIL;
    }
    if (read_len < 0) {
        ESP_LOGW(TAG, "poll failed (read_len<0, HTTP %d)", code);
        if (err_class != NULL) {
            *err_class = SVC_ERRC_TRANSPORT;
        }
        free(resp);
        return ESP_FAIL;
    }
    // Error-class dle HTTP statusu (sec 5.1) - vzdy, bez ohledu na 2xx/4xx/5xx.
    if (err_class != NULL) {
        *err_class = http_err_class(code);
    }
    if (code < 200 || code >= 300) {
        ESP_LOGW(TAG, "poll failed (HTTP %d)", code);
        free(resp);
        return ESP_FAIL;
    }

    cJSON *j = cJSON_Parse(resp);
    free(resp);
    if (j == NULL) {
        return ESP_FAIL;
    }
    cJSON *jstatus = cJSON_GetObjectItem(j, "status");
    *status = status_from_str(cJSON_IsString(jstatus) ? jstatus->valuestring : NULL);

    // Ulozeni prepisu na SD, kdyz je hotovo.
    if (*status == SVC_TRANSCRIBE_DONE && transcript_out_path != NULL) {
        cJSON *jt = cJSON_GetObjectItem(j, "transcript");
        if (cJSON_IsString(jt) && jt->valuestring != NULL) {
            size_t tlen = strlen(jt->valuestring);
            if (fsutil_write_atomic(transcript_out_path, jt->valuestring, tlen) == ESP_OK) {
                ESP_LOGI(TAG, "transcript saved -> %s", transcript_out_path);
            } else {
                ESP_LOGE(TAG, "cannot write transcript to %s", transcript_out_path);
                if (err_class != NULL) {
                    *err_class = SVC_ERRC_WRITE;
                }
            }
        }
    }
    cJSON_Delete(j);
    return ESP_OK;
}

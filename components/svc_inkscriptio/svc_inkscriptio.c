#include "svc_inkscriptio.h"
#include "fs_replace.h"
#include "provider_cfg.h"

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
#include "esp_mac.h"
#include "fnv1a.h"
#include "http_err.h"
#include "json_stream.h"
#include "resp_field.h"

static const char *TAG = "svc_inkscriptio";

#define MULTIPART_BOUNDARY  "----ainoterBOUNDARY7MA4YWxkTrZu0gW"
// Boundary pro provider openai (jen [A-Za-z0-9-], validuje provider_multipart_head).
#define MULTIPART_BOUNDARY_ID "ainoterBOUNDARY7MA4YWxkTrZu0gW"
#define HTTP_TIMEOUT_MS     30000
// Kus WAV ctene ze SD a posilane do TLS pri uploadu. Vetsi kus = mene fread
// (vicesektorove cteni) a mene volani do TLS vrstvy. Buffer je v PSRAM: 16 kB
// vnitrni pameti behem uploadu chybelo TLS (handshake selhal), karta cte pres
// staly mezibuffer v hal_storage.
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
    // Jiny provider: prefix + model, takze zmena providera i modelu zneplatni
    // stare .job/.err. InkScriptio: "v1|" = verze API. Firmware pro /api/device
    // mel otisk bez ni, takze po upgradu plati .job/.err za zastarale: job_id
    // z te doby API v1 nevyda a .err 4xx mohl vzniknout jen proto, ze stare
    // cesty uz vracely 404.
    char kanon[sizeof(cfg->base_url) + sizeof(cfg->token) + sizeof(cfg->model) + 64];
    if (cfg->provider == SVC_PROVIDER_OPENAI) {
        // vc. limitu velikosti: jeho zmena musi znovu otevrit polozky zaparkovane
        // jako "prilis velky soubor"
        snprintf(kanon, sizeof(kanon), "openai|%s|%s|%s|%s|%d",
                 cfg->base_url, cfg->token, cfg->model, cfg->language, cfg->max_upload_mb);
    } else {
        snprintf(kanon, sizeof(kanon), "v1|%s|%s|%s|%s",
                 cfg->base_url, cfg->token, cfg->device_id, cfg->language);
    }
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
    // Rozdelana zmena z portalu: dokonci ji driv, nez se soubor precte. Kdyz to
    // nejde, nevime, ktery server plati -> radeji neposilat nic.
    if (!fs_replace_recover("/sdcard/server.txt")) {
        ESP_LOGE(TAG, "server.txt: rozdelanou zmenu nejde doresit - upload vypnut");
        return ESP_ERR_INVALID_STATE;
    }
    FILE *f = fopen("/sdcard/server.txt", "r");
    if (f == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->notify_on_completion = true;   // vychozi ANO (server posle email)
    cfg->transcribe_timeout_s = PROVIDER_TIMEOUT_DEFAULT;
    bool bad = false;   // neplatna hodnota noveho klice -> cely config odmitnut
    char line[256];
    char model_raw[80] = "";
    bool model_set = false;
    while (fgets(line, sizeof(line), f) != NULL) {
        // Radek delsi nez buffer: zbytek se zahodi, aby se jeho pokracovani
        // necetlo jako dalsi direktiva (napr. "allow_insecure_http=yes" schovane
        // na konci dlouheho komentare). Dlouhy komentar se preskoci, dlouha
        // direktiva = chyba configu.
        if (strchr(line, '\n') == NULL && !feof(f)) {
            int ch;
            while ((ch = fgetc(f)) != EOF && ch != '\n') {
            }
            if (line[0] != '#') {
                ESP_LOGE(TAG, "server.txt: prilis dlouhy radek");
                bad = true;
            }
            continue;
        }
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '#') {
            continue;   // komentar na vlastnim radku
        }
        if (strncmp(line, "url=", 4) == 0) {
            // koncove lomitko pryc jeste pred kontrolou delky
            size_t ul = strlen(line + 4);
            if (ul > 0 && line[4 + ul - 1] == '/') {
                line[4 + ul - 1] = '\0';
            }
            if (strlcpy(cfg->base_url, line + 4, sizeof(cfg->base_url)) >= sizeof(cfg->base_url)) {
                bad = true;
            }
        } else if (strncmp(line, "token=", 6) == 0) {
            // useknuty token by vedl jen k nesrozumitelnemu 401
            if (strlcpy(cfg->token, line + 6, sizeof(cfg->token)) >= sizeof(cfg->token)) {
                bad = true;
            }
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
            // Nezname jmeno = chyba (nesmi tise poslat nahravku jinam).
            provider_kind_t k;
            if (provider_kind_parse(line + 9, &k)) {
                cfg->provider = (k == PROVIDER_KIND_OPENAI) ? SVC_PROVIDER_OPENAI
                                                            : SVC_PROVIDER_INKSCRIPTIO;
            } else {
                ESP_LOGE(TAG, "server.txt: neznamy provider");
                bad = true;
            }
        } else if (strncmp(line, "model=", 6) == 0) {
            // validuje se az po nacteni providera (klic plati jen pro openai)
            model_set = true;
            if (strlcpy(model_raw, line + 6, sizeof(model_raw)) >= sizeof(model_raw)) {
                model_raw[0] = '\0';   // prilis dlouhy = neplatny
            }
        } else if (strncmp(line, "transcribe_timeout_s=", 21) == 0) {
            if (!provider_timeout_parse(line + 21, &cfg->transcribe_timeout_s)) {
                ESP_LOGE(TAG, "server.txt: transcribe_timeout_s mimo 30-3600");
                bad = true;
            }
        } else if (strncmp(line, "allow_insecure_http=", 20) == 0) {
            if (!provider_yesno_parse(line + 20, &cfg->allow_http)) {
                ESP_LOGE(TAG, "server.txt: allow_insecure_http musi byt yes/no");
                bad = true;
            }
        } else if (strncmp(line, "max_upload_mb=", 14) == 0) {
            size_t dl = strlen(line + 14);
            int mb = (dl >= 1 && dl <= 4 && strspn(line + 14, "0123456789") == dl)
                         ? atoi(line + 14) : -1;
            if (mb < 0 || mb > 4000) {
                ESP_LOGE(TAG, "server.txt: max_upload_mb mimo 0-4000");
                bad = true;
            } else {
                cfg->max_upload_mb = mb;
            }
        }
    }
    // Chyba karty uprostred souboru: zacatek by mohl dat dohromady starou adresu
    // a cizi token -> neplati nic.
    if (ferror(f)) {
        ESP_LOGE(TAG, "server.txt: chyba cteni - upload vypnut");
        bad = true;
    }
    fclose(f);

    // Odstran koncova lomitka z base_url.
    size_t n = strlen(cfg->base_url);
    while (n > 0 && cfg->base_url[n - 1] == '/') {
        cfg->base_url[--n] = '\0';
    }
    if (cfg->language[0] == '\0') {
        strlcpy(cfg->language, "cs", sizeof(cfg->language));   // vychozi jazyk
    }
    strlcpy(cfg->model, provider_default_model(cfg->base_url), sizeof(cfg->model));
    if (cfg->provider == SVC_PROVIDER_OPENAI && model_set) {
        if (provider_model_valid(model_raw)) {
            strlcpy(cfg->model, model_raw, sizeof(cfg->model));
        } else {
            ESP_LOGE(TAG, "server.txt: neplatny model");
            bad = true;
        }
    }
    if (bad) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->base_url[0] == '\0') {
        return ESP_ERR_NOT_FOUND;
    }
    // HTTPS-only: token/audio nesmi jit po nezabezpecenem spoji. Vyjimka jen
    // pro provider openai s vyslovnym allow_insecure_http=yes (server v LAN/VPN).
    bool http_ok = (cfg->provider == SVC_PROVIDER_OPENAI) && cfg->allow_http;
    if (strncmp(cfg->base_url, "https://", 8) != 0 &&
        !(http_ok && strncmp(cfg->base_url, "http://", 7) == 0)) {
        ESP_LOGE(TAG, "server url neni https:// - odmitnuto");
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->provider == SVC_PROVIDER_OPENAI) {
        char ep[192];
        if (!provider_url_valid(cfg->base_url, http_ok) ||
            provider_endpoint(cfg->base_url, ep, sizeof(ep)) < 0) {
            ESP_LOGE(TAG, "server url neni platne pro provider openai");
            return ESP_ERR_INVALID_ARG;
        }
        if (strncmp(cfg->base_url, "http://", 7) == 0) {
            ESP_LOGW(TAG, "POZOR: prepis jde po nesifrovanem http (allow_insecure_http=yes)");
        }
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
    if (s_cfg.provider == SVC_PROVIDER_OPENAI) {
        if (!provider_model_valid(s_cfg.model)) {
            strlcpy(s_cfg.model, provider_default_model(s_cfg.base_url), sizeof(s_cfg.model));
        }
        if (s_cfg.transcribe_timeout_s < PROVIDER_TIMEOUT_MIN ||
            s_cfg.transcribe_timeout_s > PROVIDER_TIMEOUT_MAX) {
            s_cfg.transcribe_timeout_s = PROVIDER_TIMEOUT_DEFAULT;
        }
    }
    // token je tajemstvi -> logujeme jen jeho pritomnost, ne hodnotu
    ESP_LOGI(TAG, "init: provider=%s url=%s lang=%s token=%s",
             s_cfg.provider == SVC_PROVIDER_OPENAI ? "openai" : "inkscriptio",
             s_cfg.base_url, s_cfg.language, s_cfg.token[0] ? "<set>" : "<none>");
    server_fp_update(&s_cfg);
    // Only after the fingerprint: it must keep describing server.txt, otherwise
    // the firmware update alone would send unfinished recordings again.
    uint8_t mac[6] = {0};
    if (esp_efuse_mac_get_default(mac) != ESP_OK) {
        ESP_LOGW(TAG, "MAC address not available for the default device name");
    }
    provider_device_name(s_cfg.device_id, sizeof(s_cfg.device_id), mac);
    return ESP_OK;
}

uint32_t svc_inkscriptio_server_fp(void)
{
    return s_server_fp;
}

uint32_t svc_inkscriptio_srv_fp(void)
{
    char kanon[sizeof(s_cfg.base_url) + sizeof(s_cfg.token) + 2];
    snprintf(kanon, sizeof(kanon), "%s|%s", s_cfg.base_url, s_cfg.token);
    return fsutil_fnv1a_str(kanon);
}

bool svc_inkscriptio_keeps_audio(void)
{
    return !s_cfg.delete_after;
}

// ---------------- Pomocne ----------------

static void set_auth_header(esp_http_client_handle_t c)
{
    // KONVENCE: token je tajemstvi -> NIKDY nelogovat jeho hodnotu (jen <set>/<none>).
    char auth[sizeof("Bearer ") + PROVIDER_TOKEN_MAX];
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

esp_err_t svc_inkscriptio_upload(const char *wav_path, const char *recording_id,
                                 const char *title,
                                 const char *extra_tag, bool keep_audio,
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

    // rec_id = oznaceni nahravky pro cloveka (nazev souboru bez pripony).
    char rec_id[40];
    strlcpy(rec_id, fname, sizeof(rec_id));
    char *rdot = strrchr(rec_id, '.');
    if (rdot != NULL) {
        *rdot = '\0';
    }
    // recording_id = stabilni klic; server podle device_id + recording_id pozna
    // opakovane odeslani.
    if (recording_id == NULL || recording_id[0] == '\0') {
        recording_id = rec_id;
    }

    // meta JSON pres cJSON (spravny escaping vsech retezcu; duration z velikosti
    // PCM: (fsize-44)/32000 B/s). Nahrazuje rucni snprintf (escaping + mn-overflow).
    long dur = (fsize > 44) ? (fsize - 44) / 32000 : 0;
    cJSON *mj = cJSON_CreateObject();
    if (mj == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }
    // Without these the server would use its own defaults (it could keep audio
    // that must be deleted), so a field that does not fit in memory stops it all.
    bool ok = cJSON_AddStringToObject(mj, "device_id", s_cfg.device_id) != NULL;
    ok = ok && cJSON_AddStringToObject(mj, "recording_id", recording_id) != NULL;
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
    ok = ok && cJSON_AddBoolToObject(mj, "delete_after_transcription", !keep_audio) != NULL;
    // Bez vlastniho nazvu "<zarizeni> <nahravka>" (noter-01 rec_0074): stejne
    // oznaceni jako na displeji a je videt, kdo nahravku poslal. Jinak by si server
    // udelal nazev z casu prijeti. Typ (schuzka/ukol) nese tag.
    char auto_title[sizeof(s_cfg.device_id) + sizeof(rec_id) + 1];
    if (title == NULL || title[0] == '\0') {
        snprintf(auto_title, sizeof(auto_title), "%s%s%s", s_cfg.device_id,
                 s_cfg.device_id[0] != '\0' ? " " : "", rec_id);
        title = auto_title;
    }
    cJSON_AddStringToObject(mj, "title", title);
    // tags: CSV "a,b" -> ["a","b"] (kazdy tag escapovan zvlast)
    cJSON *tags = cJSON_AddArrayToObject(mj, "tags");
    ok = ok && tags != NULL;
    if (ok) {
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
        // extra_tag: the type of the recording, added to the global tags.
        if (extra_tag != NULL && extra_tag[0] != '\0') {
            ok = cJSON_AddItemToArray(tags, cJSON_CreateString(extra_tag));
        }
    }
    char *meta = ok ? cJSON_PrintUnformatted(mj) : NULL;
    cJSON_Delete(mj);
    if (meta == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    char *pre = NULL;
    int pre_len = asprintf(&pre,
        "--" MULTIPART_BOUNDARY "\r\n"
        "Content-Disposition: form-data; name=\"meta\"\r\n"
        "Content-Type: application/json\r\n\r\n%s\r\n"
        "--" MULTIPART_BOUNDARY "\r\n"
        "Content-Disposition: form-data; name=\"audio\"; filename=\"%s\"\r\n"
        "Content-Type: audio/wav\r\n\r\n",
        meta, fname);
    cJSON_free(meta);   // meta uz je zkopirovan v pre
    if (pre_len < 0) {
        fclose(f);
        return ESP_ERR_NO_MEM;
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
    uint8_t *buf = heap_caps_malloc(UPLOAD_CHUNK, MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        fclose(f);
        free(pre);
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    if (c == NULL) {
        fclose(f);
        free(buf);
        free(pre);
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
        free(pre);
        esp_http_client_cleanup(c);
        return err;
    }

    bool write_failed = (esp_http_client_write(c, pre, pre_len) != pre_len);
    free(pre);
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

// ---------------- Synchronni prepis (provider openai) ----------------

svc_provider_t svc_inkscriptio_provider(void)
{
    return s_cfg_set ? s_cfg.provider : SVC_PROVIDER_INKSCRIPTIO;
}

// Odpoved po hlavickach: strop doby cteni tela a syrove velikosti (JSON s \uXXXX
// escapy muze byt nekolikrat vetsi nez dekodovany text).
#define SYNC_BODY_TIMEOUT_MS   120000
#define SYNC_BODY_RAW_MAX      (6u * POLL_TRANSCRIPT_MAX)

esp_err_t svc_inkscriptio_transcribe_sync(const char *wav_path,
                                          const char *transcript_out_path,
                                          void (*body_sent_cb)(void),
                                          svc_err_class_t *err_class)
{
    if (err_class != NULL) {
        *err_class = SVC_ERRC_NONE;
    }
    // Od ted kazdy navrat pred odeslanim tela vola body_sent_cb (parovani s
    // volajicim, ktery pred volanim zapnul WiFi high-throughput).
#define SYNC_EARLY_RETURN(rc) do { if (body_sent_cb != NULL) { body_sent_cb(); } return (rc); } while (0)
    if (!s_cfg_set || s_cfg.provider != SVC_PROVIDER_OPENAI || wav_path == NULL ||
        transcript_out_path == NULL) {
        SYNC_EARLY_RETURN(ESP_ERR_INVALID_STATE);
    }
    struct stat st;
    if (stat(wav_path, &st) != 0) {
        ESP_LOGE(TAG, "stat('%s') failed", wav_path);
        SYNC_EARLY_RETURN(ESP_FAIL);
    }
    uint32_t fsize = (uint32_t)st.st_size;   // st_size je 32bit se znamenkem, FAT bez
    // Znamy limit serveru: neposilat, co server jiste odmitne (trvala chyba).
    if (s_cfg.max_upload_mb > 0 &&
        fsize > (uint32_t)s_cfg.max_upload_mb * 1024u * 1024u) {
        ESP_LOGE(TAG, "sync: soubor %u B je nad max_upload_mb=%d - neodeslano",
                 (unsigned)fsize, s_cfg.max_upload_mb);
        if (err_class != NULL) {
            *err_class = SVC_ERRC_HTTP_4XX;
        }
        SYNC_EARLY_RETURN(ESP_ERR_INVALID_SIZE);
    }

    char url[192];
    char pre[640];
    int pre_len = provider_multipart_head(MULTIPART_BOUNDARY_ID, s_cfg.model, s_cfg.language,
                                          pre, sizeof(pre));
    if (provider_endpoint(s_cfg.base_url, url, sizeof(url)) < 0 || pre_len < 0) {
        ESP_LOGE(TAG, "sync: neplatna konfigurace (url/model/jazyk)");
        if (err_class != NULL) {
            *err_class = SVC_ERRC_HTTP_4XX;   // trvala chyba configu
        }
        SYNC_EARLY_RETURN(ESP_ERR_INVALID_ARG);
    }
    static const char epi[] = "\r\n--" MULTIPART_BOUNDARY_ID "--\r\n";
    const int epi_len = (int)sizeof(epi) - 1;
    // content_len je int: WAV do 2 GB (nahravka ma strop delky radove stovky MB)
    if (fsize > 0x7FFF0000u) {
        if (err_class != NULL) {
            *err_class = SVC_ERRC_HTTP_4XX;   // tenhle klient to neposle nikdy
        }
        SYNC_EARLY_RETURN(ESP_ERR_INVALID_SIZE);
    }
    int content_len = pre_len + (int)fsize + epi_len;

    poll_io_t *io = calloc(1, sizeof(*io));
    uint8_t *buf = heap_caps_malloc(UPLOAD_CHUNK, MALLOC_CAP_SPIRAM);
    FILE *f = fopen(wav_path, "rb");
    if (io == NULL || buf == NULL || f == NULL) {
        free(io);
        free(buf);
        esp_err_t early = (f == NULL) ? ESP_FAIL : ESP_ERR_NO_MEM;
        if (f != NULL) {
            fclose(f);
        }
        if (err_class != NULL) {
            *err_class = SVC_ERRC_TRANSPORT;
        }
        SYNC_EARLY_RETURN(early);
    }
    io->path = transcript_out_path;
    json_stream_init_text(&io->js, poll_on_transcript, io, "text");

    esp_http_client_config_t hc = {
        .url                   = url,
        .method                = HTTP_METHOD_POST,
        .timeout_ms            = HTTP_TIMEOUT_MS,
        .crt_bundle_attach     = esp_crt_bundle_attach,
        .disable_auto_redirect = true,   // audio ani token nesmi odejit jinam
        .keep_alive_enable     = true,   // dlouhe ticho behem prepisu (NAT)
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    esp_err_t ret = ESP_FAIL;
    svc_err_class_t ec = SVC_ERRC_TRANSPORT;
    bool sent = false;
    int code = -1;
    if (c == NULL) {
        goto out;
    }
    if (s_cfg.token[0] != '\0') {
        set_auth_header(c);
    }
    esp_http_client_set_header(c, "Content-Type",
                               "multipart/form-data; boundary=" MULTIPART_BOUNDARY_ID);
    esp_http_client_set_header(c, "Accept", "application/json");

    esp_err_t err = esp_http_client_open(c, content_len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sync: http open failed: %s", esp_err_to_name(err));
        ec = is_tls_err(err) ? SVC_ERRC_TLS : SVC_ERRC_TRANSPORT;
        goto out;
    }
    // Telo: kazdy zapis se kontroluje (0 = timeout by tise useknul telo).
    bool ok = esp_http_client_write(c, pre, pre_len) == pre_len;
    uint32_t total = 0;
    while (ok) {
        size_t n = fread(buf, 1, UPLOAD_CHUNK, f);
        if (n == 0) {
            break;
        }
        ok = esp_http_client_write(c, (const char *)buf, (int)n) == (int)n;
        total += (uint32_t)n;
    }
    ok = ok && !ferror(f) && total == fsize;   // soubor se nezkratil / chyba cteni
    ok = ok && esp_http_client_write(c, epi, epi_len) == epi_len;
    if (!ok) {
        ESP_LOGW(TAG, "sync: odeslani tela selhalo (%u/%u B)", (unsigned)total, (unsigned)fsize);
        goto out;
    }
    sent = true;
    if (body_sent_cb != NULL) {
        body_sent_cb();   // volajici vrati WiFi do usporneho rezimu
    }

    // Cekani na odpoved: server mlci, dokud neprepise. Jedno cteni hlavicek s
    // timeoutem = cely rozpocet (pomaly "kapajici" server ho muze prekrocit
    // nejvys o dalsi cteni; pro vlastni server v LAN prijatelne).
    ESP_LOGI(TAG, "sync: %u B odeslano, cekam na prepis (max %d s)", (unsigned)fsize,
             s_cfg.transcribe_timeout_s);
    esp_http_client_set_timeout_ms(c, s_cfg.transcribe_timeout_s * 1000);
    int64_t hdr = esp_http_client_fetch_headers(c);
    if (hdr < 0) {
        ESP_LOGW(TAG, "sync: odpoved neprisla (%s)",
                 hdr == -ESP_ERR_HTTP_EAGAIN ? "timeout" : "chyba spojeni");
        goto out;
    }
    code = esp_http_client_get_status_code(c);
    ec = http_err_class_ex(code, NULL);   // 429 = wait, not a refusal
    if (code < 200 || code >= 300) {
        // Telo chyby se neloguje (muze nest tajemstvi nebo text nahravky).
        ESP_LOGE(TAG, "sync: http %d", code);
        goto out;
    }
    ec = SVC_ERRC_TRANSPORT;
    esp_http_client_set_timeout_ms(c, HTTP_TIMEOUT_MS);
    int64_t body_deadline = esp_timer_get_time() + (int64_t)SYNC_BODY_TIMEOUT_MS * 1000;
    uint32_t raw = 0;
    json_stream_rc_t jrc = JSON_STREAM_OK;
    bool read_ok = true;
    for (;;) {
        int n = esp_http_client_read(c, io->rbuf, sizeof(io->rbuf));
        if (n == 0) {
            break;
        }
        raw += (n > 0) ? (uint32_t)n : 0;
        if (n < 0 || raw > SYNC_BODY_RAW_MAX || esp_timer_get_time() > body_deadline) {
            read_ok = false;
            break;
        }
        jrc = json_stream_feed(&io->js, io->rbuf, (size_t)n);
        if (jrc != JSON_STREAM_OK) {
            break;
        }
    }
    if (esp_timer_get_time() > body_deadline) {
        read_ok = false;   // i kdyz posledni cteni skoncilo "uspesne" po limitu
    }
    if (read_ok && jrc == JSON_STREAM_OK) {
        jrc = json_stream_finish(&io->js);
    }
    // Na rozdil od pollu se vyzaduje i uplny HTTP ramec: nic jineho nez JSON
    // (zadny status) nepotvrzuje, ze odpoved je cela.
    if (!read_ok || jrc != JSON_STREAM_OK || !esp_http_client_is_complete_data_received(c)) {
        ESP_LOGW(TAG, "sync: odpoved neuplna/neplatna (json=%d, %u B)", (int)jrc, (unsigned)raw);
        goto out;
    }
    if (!json_stream_transcript_is_string(&io->js)) {
        // 2xx bez textoveho pole "text" = chyba serveru/protokolu, ne prazdny prepis.
        ESP_LOGE(TAG, "sync: odpoved nema retezec \"text\"");
        ec = SVC_ERRC_HTTP_5XX;
        goto out;
    }
    // Potvrzeni .txt (prazdny text -> zadny kus -> soubor se zalozi az tady).
    if (!io->write_failed && !io->opened) {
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
        ec = SVC_ERRC_WRITE;
        goto out;
    }
    ESP_LOGI(TAG, "sync: transcript saved -> %s (%u B)", io->path, (unsigned)io->written);
    ec = SVC_ERRC_NONE;
    ret = ESP_OK;

out:
    if (!sent && body_sent_cb != NULL) {
        body_sent_cb();   // parovani s volajicim i pri chybe pred odeslanim
    }
    if (c != NULL) {
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    if (io->opened) {
        fsutil_stream_abort(&io->fs);
    }
    fclose(f);
    free(buf);
    free(io);
    if (err_class != NULL) {
        *err_class = ec;
    }
    return ret;
}

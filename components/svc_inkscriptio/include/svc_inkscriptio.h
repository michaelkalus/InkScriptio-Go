// svc_inkscriptio - klient prepisove sluzby (device -> server)
//
// Base URL a token jsou KONFIGUROVATELNE (uzivatel si zvoli vlastni server).
// Provider je enum pripraveny na rozsireni - zatim implementovan jen
// InkScriptio (async job model dle API kontraktu v documentation.md).
// Dalsi providery (OpenAI-compatible, vlastni) viz roadmap.
//
// Konfigurace se cte z /sdcard/server.txt (klice: provider, url, token,
// device_id). Zarizeni tak neni natvrdo vazane na jeden server.
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "provider_cfg.h"
#include "http_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SVC_PROVIDER_INKSCRIPTIO = 0,
    SVC_PROVIDER_OPENAI,   // OpenAI-kompatibilni POST /v1/audio/transcriptions (sync)
    // Roadmap: SVC_PROVIDER_CUSTOM
} svc_provider_t;

typedef struct {
    svc_provider_t provider;
    char base_url[128];   // bez koncoveho lomitka, napr. "https://ink.example.cz"
    char token[PROVIDER_TOKEN_MAX + 1];   // Bearer token
    char device_id[32];   // blank = init uses "go-" and the end of the MAC address
    char language[8];     // "cs" / "en" ... (vychozi "cs"); ISO 639-1 pro Whisper
    char tags[96];        // CSV tagy do meta (vychozi = device_id); filtrovani na serveru
    bool notify_on_completion;   // server posle email po dokonceni (vychozi true)
    bool delete_after;           // server smaze audio po prepisu (vychozi false)
    // --- jen provider openai ---
    char model[64];              // default: provider_default_model()
    int  transcribe_timeout_s;   // cekani na odpoved po odeslani tela (30-3600, vychozi 600)
    bool allow_http;             // allow_insecure_http=yes: povoli http:// (LAN/VPN)
    int  max_upload_mb;          // 0 = bez limitu; vetsi soubor se neposle (trvala chyba)
} svc_inkscriptio_cfg_t;

typedef enum {
    SVC_TRANSCRIBE_UNKNOWN = 0,
    SVC_TRANSCRIBE_QUEUED,
    SVC_TRANSCRIBE_PROCESSING,
    SVC_TRANSCRIBE_DONE,
    SVC_TRANSCRIBE_ERROR,
} svc_transcribe_status_t;

// Nacteni konfigurace z /sdcard/server.txt. ESP_OK jen kdyz je nactena url.
esp_err_t svc_inkscriptio_load_cfg(svc_inkscriptio_cfg_t *cfg);

// Ulozeni konfigurace do interniho stavu (kopie).
esp_err_t svc_inkscriptio_init(const svc_inkscriptio_cfg_t *cfg);

// Aktualni server_fp (fingerprint base_url|token|device_id|language z posledniho
// uspesneho init) - pro Plan 2/T3 invalidaci .job/.err pri zmene serveru.
uint32_t svc_inkscriptio_server_fp(void);

// Otisk jen serveru a klice (base_url|token): "je to porad tentyz ucet?".
// Na rozdil od server_fp ho nezmeni jazyk ani device_id.
uint32_t svc_inkscriptio_srv_fp(void);

// Global setting from server.txt (opposite of delete_after). Applies only to
// recordings made before types existed, see svc_types.
bool svc_inkscriptio_keeps_audio(void);

// Overeni konektivity + validity tokenu (GET /api/v1/me). ESP_OK jen pri 200.
// err_class: kdyz != NULL, ulozi error-class volani; smi byt NULL.
esp_err_t svc_inkscriptio_ping(svc_err_class_t *err_class);

// Nahrani WAV z SD (multipart POST). Do job_id ulozi vraceny job_id.
// title: NULL/"" = "<device_id> <nahravka>", napr. "noter-01 rec_0074".
// extra_tag: type of the recording, added to the global tags; may be NULL or "".
// keep_audio: false = the server deletes the audio once the transcript is done
// (a failed transcription leaves it there). The global setting is not used here.
// err_class: kdyz != NULL, ulozi error-class posledniho
// HTTP volani (sec 5.1); smi byt NULL kdyz volajici error-class nepotrebuje.
// SVC_ERRC_DUPLICATE = server nahravku uz ma pod jinym klicem (nebo z doby pred
// API v1) a jeji stav tomuto klici nevyda -> neopakovat, prepis je na webu.
// recording_id: NULL/"" = nazev souboru bez pripony.
esp_err_t svc_inkscriptio_upload(const char *wav_path, const char *recording_id,
                                 const char *title,
                                 const char *extra_tag, bool keep_audio,
                                 char *job_id, size_t job_id_len,
                                 svc_err_class_t *err_class);

// Dotaz na stav prepisu. Kdyz je hotovo a transcript_out_path != NULL,
// ulozi prepis jako .txt na danou cestu (offline archiv na SD).
// err_class: kdyz != NULL, ulozi error-class posledniho volani (vc. SVC_ERRC_WRITE
// pri selhani lokalniho zapisu .txt); smi byt NULL.
esp_err_t svc_inkscriptio_poll(const char *job_id, svc_transcribe_status_t *status,
                               const char *transcript_out_path,
                               svc_err_class_t *err_class);

// Aktivni provider (INKSCRIPTIO, dokud neni init).
svc_provider_t svc_inkscriptio_provider(void);

// Synchronni prepis pres OpenAI-kompatibilni endpoint (jen provider OPENAI):
// posle WAV jako multipart (model, language, response_format=json, file) a
// odpoved {"text": "..."} ulozi atomicky do transcript_out_path. .txt vznikne
// jen z uplne, platne 2xx odpovedi s retezcem "text" (i prazdnym).
// body_sent_cb (smi byt NULL) se zavola prave jednou: po odeslani tela, nebo
// pri chybe pred nim - volajici v nem vraci WiFi do usporneho rezimu.
// Blokuje az transcribe_timeout_s. err_class: 4XX = trvale odmitnuti (vc.
// souboru nad max_upload_mb), 5XX = chyba serveru / odpoved bez "text",
// TRANSPORT/TLS = sit nebo neuplna odpoved, WRITE = lokalni zapis,
// RATE_LIMITED = 429 (too many requests or no credit left): wait and try again.
esp_err_t svc_inkscriptio_transcribe_sync(const char *wav_path,
                                          const char *transcript_out_path,
                                          void (*body_sent_cb)(void),
                                          svc_err_class_t *err_class);

#ifdef __cplusplus
}
#endif

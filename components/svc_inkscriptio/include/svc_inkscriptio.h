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
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SVC_PROVIDER_INKSCRIPTIO = 0,
    // Roadmap: SVC_PROVIDER_OPENAI (sync response), SVC_PROVIDER_CUSTOM
} svc_provider_t;

typedef struct {
    svc_provider_t provider;
    char base_url[128];   // bez koncoveho lomitka, napr. "https://ink.example.cz"
    char token[96];       // Bearer token
    char device_id[32];
    char language[8];     // "cs" / "en" ... (vychozi "cs"); ISO 639-1 pro Whisper
    char tags[96];        // CSV tagy do meta (vychozi = device_id); filtrovani na serveru
    bool notify_on_completion;   // server posle email po dokonceni (vychozi true)
    bool delete_after;           // server smaze audio po prepisu (vychozi false)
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

// Overeni konektivity + validity tokenu (GET /api/device/ping).
esp_err_t svc_inkscriptio_ping(void);

// Nahrani WAV z SD (multipart POST). Do out_job_id ulozi vraceny job_id.
esp_err_t svc_inkscriptio_upload(const char *wav_path, const char *title,
                                 char *out_job_id, size_t out_len);

// Dotaz na stav prepisu. Kdyz je hotovo a transcript_out_path != NULL,
// ulozi prepis jako .txt na danou cestu (offline archiv na SD).
esp_err_t svc_inkscriptio_poll(const char *job_id, svc_transcribe_status_t *status,
                               const char *transcript_out_path);

#ifdef __cplusplus
}
#endif

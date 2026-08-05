// mode_meeting - meeting rezim: nahravka -> upload do InkScriptio -> polling
// stavu prepisu -> ulozeni prepisu .txt vedle .wav na SD.
//
// Spojuje svc_recorder (nahravka) + svc_inkscriptio (prepis) + ui (stav).
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Nacte konfiguraci serveru z /sdcard/server.txt a inicializuje klienta.
// ESP_ERR_NOT_FOUND kdyz server.txt chybi (upload se pak nedela).
esp_err_t mode_meeting_init(void);

// True kdyz je server nakonfigurovany (lze nahravat + posilat).
bool mode_meeting_ready(void);

// Spusti background worker, ktery zpracovava frontu nahravek na SD
// (.wav bez .txt = ceka na prepis). Nahravani tim neni blokovane.
void mode_meeting_start_worker(void);

// Probudi worker (volat po dokonceni nahravky).
void mode_meeting_notify(void);

// Oznami prave nahravany soubor, at ho worker preskoci (NULL = zadny).
void mode_meeting_set_active(const char *wav_path);

#ifdef __cplusplus
}
#endif

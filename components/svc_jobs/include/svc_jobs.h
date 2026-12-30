// svc_jobs - sdilena SD fronta prepisu + background worker.
// Prevzato z mode_meeting (behavior-preserving). Pozdeji sdilene i pro
// notes/task rezim. mode_* jen spousti capture a cte stav.
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "job_view.h"   // job_ui_state_t
#include "del_policy.h"
#include "types_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t svc_jobs_init(void);
bool      svc_jobs_ready(void);
void      svc_jobs_start(void);
void      svc_jobs_notify(void);
void      svc_jobs_set_active(const char *wav_path);
// New recording ("rec_0053.wav"): stores its recording_id for the server and its
// type in the .inf. Call after set_active and BEFORE svc_recorder_start, so a
// recording rescued after a power loss has them too. false = not stored, do not
// record (the choice not to keep the audio on the server would be lost).
bool      svc_jobs_recording_begin(const char *wav_name, const rec_type_t *type);
// Vraci dalsi index pro prefix ("rec_"/"task_"). Perzistentni monotonni
// citac v NVS (nikdy nerecykluje, durable per volani). -1 pri preteceni (>9999)
// nebo chybe NVS, -2 kdyz nejde precist karta.
int       svc_jobs_next_index(const char *prefix);
// Stabilni install_id (32 hex + NUL). Init z NVS; chybi -> vygeneruj+uloz.
const char *svc_jobs_install_id(void);

// Read-only nahled na stav fronty pro browse UI (mode_tasks, Plan B / T5b).
// Ctou SD - volat MIMO drzeny LVGL lock (spec v3 sec.7).

typedef struct {
    char           name[64];   // basename .wav (napr. "task_0007.wav")
    int            index;      // NNNN vyparsovany z nazvu
    job_ui_state_t state;      // viz job_view.h
    time_t         date;       // cas .wav, jinak date z .inf, jinak cas .txt; 0 = nezname
    bool           date_from_wav;
    bool           has_txt;    // prepis je na karte
} svc_jobs_item_t;

// Recordings and transcripts of one type (svc_types), also when only one of the
// two exists (name is always <base>.wav), newest first, at most cap items.
// Returns their number, -1 when stop() asked to give up (may be NULL).
int svc_jobs_list(uint16_t type_id, svc_jobs_item_t *out, int cap, bool (*stop)(void));

// UI stav polozky dle basename .wav (.txt -> DONE, aktivni .err -> ERROR,
// .err class=duplicate -> ON_WEB, txt=off nebo necitelny .inf -> NO_TXT,
// jinak PENDING). Zrcadli has_result() pres stejne ciste primitivy.
job_ui_state_t svc_jobs_item_state(const char *name);

// Bounded stream .txt pro dane .wav basename: <= cap-1 B od offset, NUL-term.
// Vraci pocet B (0 = EOF / zadny .txt), -1 chyba. Volajici loopuje offset+=n.
int svc_jobs_read_txt_chunk(const char *name, size_t offset, char *buf, size_t cap);

// ---------------- Mazani a novy prepis (web portal) ----------------

// Presny stav nahravky pro mazani (cte SD). Necitelne soubory hlasi io_error,
// nikdy je nevydava za chybejici. false = neplatne jmeno.
bool svc_jobs_view(const char *wav_name, del_view_t *out);

// Otisk zobrazeneho stavu; plati jen do restartu.
uint32_t svc_jobs_stamp(const char *wav_name, const del_view_t *v);

typedef enum {
    SVC_DEL_OK = 0,
    SVC_DEL_CHANGED,    // nahravka uz neodpovida otisku, nic se nezmenilo
    SVC_DEL_BUSY,       // nahrava se, uspava se, nebo ji nekdo pouziva
    SVC_DEL_REFUSED,    // tuhle volbu stav nahravky nedovoluje
    SVC_DEL_IO,         // karta: nic, nebo jen cast (v poradi del_order)
} svc_del_result_t;

// Blokuje nejdyl asi 2 s cekanim na ctenare + samotne mazani.
svc_del_result_t svc_jobs_delete(const char *wav_name, del_what_t what, uint32_t stamp);

// Zamerne smazany prepis (txt=off) se ma ziskat znovu: vrati nahravku do fronty.
svc_del_result_t svc_jobs_retry_txt(const char *wav_name, uint32_t stamp);

// Zmeni se, kdykoli na karte pribyla nebo ubyla nahravka ci prepis.
uint32_t svc_jobs_gen(void);

// Race-free deep sleep quiesce WORKERU (spec v3 sec.12). prepare_sleep pod
// mutexem zakaze novy worker dispatch a pocka (do timeout_ms) az dobehne
// pripadny bezici krok a s_active je prazdny (dojede uklid po nahravce). true ->
// worker v klidu, dispatch ZUSTAVA zakazany, volajici smi esp_deep_sleep_start().
// false -> timeout/busy, volajici MUSI svc_jobs_resume(). Rozhodnuti nahravat-vs-
// uspat resi main.c (s_rec_lock), NE tato funkce.
bool svc_jobs_prepare_sleep(uint32_t timeout_ms);
void svc_jobs_resume(void);
// Read-only snapshot workeru pro UI indikaci (nerozhoduje o sleepu).
bool svc_jobs_is_idle(void);
// true = fronta ma praci, ktera v nejblizsi dobe pokroci (ceka se na prepis nebo
// na dalsi odeslani). Bez WiFi a pri delsim cekani po chybe false.
bool svc_jobs_is_waiting(void);

#ifdef __cplusplus
}
#endif

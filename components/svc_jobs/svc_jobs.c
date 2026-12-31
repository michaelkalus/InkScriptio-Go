#include "svc_jobs.h"
#include "job_index.h"
#include "job_sched.h"
#include "job_seq.h"

#include <string.h>
#include <strings.h>   // strcasecmp
#include <stdio.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <unistd.h>    // unlink
#include <errno.h>
#include <time.h>
#include <limits.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs.h"

#include "svc_inkscriptio.h"
#include "svc_wifi.h"
#include "svc_time.h"
#include "ui.h"
#include "i18n.h"
#include "fsutil.h"
#include "svc_store.h"
#include "svc_types.h"
#include "hal_storage.h"
#include "err_state.h"
#include "job_view.h"
#include "job_policy.h"

static const char *TAG = "svc_jobs";

// --- Ladici parametry scheduleru (budouci optimalizace: uprav ZDE) ---
#define JOB_ATTEMPT_CAP     20      // NEuspesnych pokusu (jen kdyz WiFi up) na fazi -> .err
#define MAX_PENDING         64      // kapacita scanu i due-table (1:1)
#define JOB_NAME_MAX        64      // max delka basename .wav ve static polich
#define BACKOFF_BASE_MS     15000   // failure backoff start
#define BACKOFF_CAP_MS      300000  // failure backoff strop (~5 min)
#define POLL_BASE_MS        3000    // poll kadence kdyz server 'processing'
#define POLL_CAP_MS         30000   // poll kadence strop
#define JITTER_PCT          25      // +-25 %
#define DISPATCH_SPACING_MS 500     // min. rozestup mezi sit. dispatchi (anti-burst)
#define DEL_WAIT_MS         2000    // mazani: cekani, az nahravku ostatni pusti
#define IDLE_WAIT_MS        60000   // probuzeni kdyz neni prace
#define WAITING_MS          45000   // dalsi krok do teto doby = ceka se na prepis (viz POLL_CAP_MS)
#define WIFI_WAIT_MS        15000   // cekani kdyz je WiFi dole
#define HOLD_RECHECK_MS     60000   // pri spolecnem cekani (429/API vyp) prehodnotit nejpozdeji za
#define RETRY_COOLDOWN_S    3600    // strukturovany .err: cooldown pred RETRY (sec 5.x)
// ---------------------------------------------------------------------

static bool s_ready = false;
static TaskHandle_t s_worker = NULL;
static char s_active[STORE_PATH_MAX] = "";   // prave nahravany soubor (worker preskoci)
static char s_install_id[33] = "";         // 32 hex + NUL; prazdne = jeste nenacteno

static SemaphoreHandle_t s_lock = NULL;      // chrani s_dispatch_disabled/s_step_*/s_del_busy/s_active
static bool s_dispatch_disabled = false;     // prepare_sleep zakazal novy worker krok
static bool s_step_busy = false;             // worker je uprostred step_one
static char s_step_name[JOB_NAME_MAX] = "";  // na ktere nahravce
static bool s_del_busy = false;              // portal prave maze (uspani a restart pockaji)

static atomic_uint_least32_t s_gen;          // zmena obsahu karty (svc_jobs_gen)
static uint32_t s_boot_nonce;                // otisky formularu plati jen do restartu
static volatile bool s_waiting = false;      // viz svc_jobs_is_waiting (pise jen worker)

// RAM due-table (file-scope static; worker je jediny vlastnik, zadny zamek)
typedef struct {
    char    name[JOB_NAME_MAX];   // basename .wav; prazdne = volny slot
    int64_t due_us;               // uptime us; 0 = due now
    int     poll_iter;
    bool    dup;                  // server hlasil duplicate, ale .err se nezapsal
} due_slot_t;
static due_slot_t s_due[MAX_PENDING];

static net_hold_t s_hold;         // spolecne cekani fronty (jen worker, jen RAM)

// Pracovni pole pro scan/pick (static, mimo 12KB stack workeru)
static char             s_names[MAX_PENDING][JOB_NAME_MAX];
static job_due_entry_t  s_entries[MAX_PENDING];

// ---------------- Init / stav ----------------

esp_err_t svc_jobs_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "mutex alloc selhal - quiesce degradovan (sleep se zablokuje pokud bezi worker)");
        }
    }

    s_boot_nonce = esp_random();

    // Baseline install_id musi existovat po kazdem bootu bez ohledu na to,
    // jestli je server nakonfigurovan (nize muze funkce skoncit predcasne).
    (void)svc_jobs_install_id();

    // On the heap: the main task has a small stack.
    svc_inkscriptio_cfg_t *cfg = calloc(1, sizeof(*cfg));
    if (cfg == NULL) {
        s_ready = false;
        return ESP_ERR_NO_MEM;
    }
    if (svc_inkscriptio_load_cfg(cfg) != ESP_OK) {
        ESP_LOGW(TAG, "no /sdcard/server.txt - upload/prepis vypnut");
        free(cfg);
        s_ready = false;
        return ESP_ERR_NOT_FOUND;
    }
    // No default type tag here: every recording brings its own (svc_types), and
    // the global tags= from server.txt are added to all of them.
    esp_err_t r = svc_inkscriptio_init(cfg);
    free(cfg);
    if (r != ESP_OK) {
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

static inline void jobs_lock(void)   { if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY); }
static inline void jobs_unlock(void) { if (s_lock != NULL) xSemaphoreGive(s_lock); }

// Snapshoty pod zamkem (spec v3 sec.12: ZADNE nezamcene cteni s_active).
// quiet_locked = worker v klidu (JEN pod drzenym zamkem): zadny bezici krok,
// zadne mazani a
// zadna aktivni nahravka (s_active dojede uklid po skonceni nahravky).
static inline bool quiet_locked(void)
{
    return !s_step_busy && !s_del_busy && s_active[0] == '\0';
}
static bool active_is_empty(void)
{
    jobs_lock();
    bool e = (s_active[0] == '\0');
    jobs_unlock();
    return e;
}
static void active_snapshot(char *out, size_t cap)
{
    jobs_lock();
    strlcpy(out, s_active, cap);
    jobs_unlock();
}

void svc_jobs_set_active(const char *wav_path)
{
    jobs_lock();
    if (wav_path != NULL) {
        strlcpy(s_active, wav_path, sizeof(s_active));
    } else {
        s_active[0] = '\0';
        atomic_fetch_add(&s_gen, 1);
    }
    jobs_unlock();
}

uint32_t svc_jobs_gen(void)
{
    return atomic_load(&s_gen);
}

bool svc_jobs_recording_begin(const char *wav_name, const rec_type_t *type)
{
    char base[24];
    char rid[40];
    char id[8];
    snprintf(base, sizeof(base), "%.*s", (int)strcspn(wav_name, "."), wav_name);
    if (!rid_format(base, svc_jobs_install_id(), rid, sizeof(rid))) {
        return false;
    }
    snprintf(id, sizeof(id), "%u", type->id);
    const char *const kv[][2] = {
        { "rid", rid },
        { "type", id },
        { "tag", type->name },
        { "store", type->keep ? "1" : "0" },
    };
    return svc_store_inf_set(wav_name, kv, sizeof(kv) / sizeof(kv[0]));   // logs failures
}

// Mapovani prefixu na NVS klic citace. NULL = neznamy prefix.
static const char *seq_key_for(const char *prefix)
{
    if (strncasecmp(prefix, "task_", 5) == 0) {
        return "task_seq";
    }
    if (strncasecmp(prefix, "rec_", 4) == 0) {
        return "rec_seq";
    }
    return NULL;
}

static store_kind_t kind_for(const char *prefix)
{
    return (strncasecmp(prefix, "task_", 5) == 0) ? STORE_KIND_TASK : STORE_KIND_REC;
}

// Dalsi index pro prefix: max(NVS <prefix>seq, sd_max)+1, zapsano do NVS
// (commit) PRED navratem -> durable per volani, nikdy nerecykluje.
// -1 pri neznamem prefixu, chybe NVS nebo preteceni (>9999, nezapisuje),
// -2 kdyz nejde precist karta.
int svc_jobs_next_index(const char *prefix)
{
    const char *key = seq_key_for(prefix);
    if (key == NULL) {
        ESP_LOGE(TAG, "next_index: neznamy prefix");
        return -1;
    }

    // sd_max = nejvyssi cislo na karte (vsechny slozky, vsechny pripony; -1 = zadne).
    store_kind_t kind = kind_for(prefix);
    int sd_max = svc_store_max_index(kind);
    if (sd_max < -1) {
        ESP_LOGE(TAG, "next_index: kartu nejde precist");
        return -2;
    }

    uint32_t stored = 0;
    nvs_handle_t h;
    if (nvs_open("ainoter", NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "next_index: nvs_open failed");
        return -1;
    }
    nvs_get_u32(h, key, &stored);   // chybi -> stored zustane 0
    uint32_t n = seq_next(stored, sd_max);
    if (n > 9999u) {
        ESP_LOGE(TAG, "index space exhausted for %s", prefix);
        nvs_close(h);
        return -1;
    }
    if (nvs_set_u32(h, key, n) != ESP_OK || nvs_commit(h) != ESP_OK) {
        ESP_LOGE(TAG, "next_index: nvs commit failed");
        nvs_close(h);
        return -1;   // nedurable -> nezakladej soubor
    }
    nvs_close(h);
    svc_store_note_index(kind, (int)n);
    return (int)n;
}

// Stabilni install_id (32 hex + NUL): nacte z NVS, chybi -> vygeneruje a
// ulozi. Kdyz je NVS nedostupna, vrati ephemeral id platne jen pro tento boot.
const char *svc_jobs_install_id(void)
{
    if (s_install_id[0] != '\0') {
        return s_install_id;
    }
    nvs_handle_t h;
    size_t len = sizeof(s_install_id);
    bool ok = false;
    if (nvs_open("ainoter", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_get_str(h, "install_id", s_install_id, &len) == ESP_OK &&
            strlen(s_install_id) == 32) {
            ok = true;
        } else {
            uint8_t b[16];
            esp_fill_random(b, sizeof(b));           // >=128 bit
            install_id_format(b, s_install_id);
            if (nvs_set_str(h, "install_id", s_install_id) == ESP_OK &&
                nvs_commit(h) == ESP_OK) {
                ok = true;
                ESP_LOGI(TAG, "install_id generated");
            } else {
                ESP_LOGW(TAG, "install_id: nvs persist failed (ephemeral this boot)");
            }
        }
        nvs_close(h);
    }
    if (!ok && s_install_id[0] == '\0') {
        // krajni fallback: nvs_open selhal uplne -> generuj ephemeral
        uint8_t b[16];
        esp_fill_random(b, sizeof(b));
        install_id_format(b, s_install_id);
        ESP_LOGW(TAG, "install_id: nvs unavailable (ephemeral this boot)");
    }
    return s_install_id;
}

// ---------------- Pomocne: cas / jitter ----------------

static inline int64_t now_us(void)
{
    return esp_timer_get_time();
}

// Rozptyl +-JITTER_PCT % kolem ms.
static int with_jitter(int ms)
{
    int j = (int)(esp_random() % (2 * JITTER_PCT + 1)) - JITTER_PCT;   // [-J..+J]
    return ms + (int)((int64_t)ms * j / 100);
}

static inline int64_t ms_to_us(int ms)
{
    return (int64_t)ms * 1000;
}

// ---------------- Pomocne: provider ----------------

// Kdo prepis vytvoril (az kdyz je .txt ulozeny). Selhani nic nemeni.
static void note_via(const char *name, const char *via)
{
    const char *const kv[][2] = { { "via", via } };
    (void)svc_store_inf_set(name, kv, 1);
}

// The server accepted the recording: job number, server fingerprint and whether
// it was asked to keep the audio.
static void note_accepted(const char *name, const char *job_id, bool keep)
{
    char srv[12];
    snprintf(srv, sizeof(srv), "%lu", (unsigned long)svc_inkscriptio_srv_fp());
    const char *const kv[][2] = {
        { "job", job_id },
        { "srv", srv },
        { "keep", keep ? "1" : "0" },
    };
    (void)svc_store_inf_set(name, kv, sizeof(kv) / sizeof(kv[0]));
}

// Sync provider: telo je odeslane (nebo se neodesle) -> WiFi zpet do usporneho
// rezimu; samotne cekani na prepis uz propustnost nepotrebuje.
static void sync_body_sent(void)
{
    svc_wifi_set_high_throughput(false);
}

// Mapovani http_err/svc_err_class_t (T0c) na perzistovanou err_class_t (T3).
static err_class_t map_svc_err(svc_err_class_t e)
{
    switch (e) {
        case SVC_ERRC_HTTP_4XX: return ERR_CLASS_4XX;
        case SVC_ERRC_HTTP_5XX: return ERR_CLASS_5XX;
        case SVC_ERRC_TLS:      return ERR_CLASS_TLS;
        case SVC_ERRC_WRITE:    return ERR_CLASS_WRITE;
        default:                return ERR_CLASS_TRANSPORT;   // NONE/TRANSPORT
    }
}

// Nacteny .err polozky.
typedef struct {
    bool               exists;
    err_parse_result_t pr;
    err_disposition_t  disp;     // plati jen pro ERR_PARSE_STRUCTURED
} err_info_t;

// false = kartu nejde cist (nevime, jestli .err je).
static bool read_err(const char *wav_name, err_info_t *out)
{
    *out = (err_info_t){ .exists = false, .pr = ERR_PARSE_LEGACY, .disp = ERR_DISPOSITION_RETRY };
    char p[STORE_PATH_MAX];
    if (!svc_store_sibling_path(wav_name, STORE_ERR, p, sizeof(p))) {
        return false;
    }
    store_state_t st = svc_store_state(p);
    if (st != STORE_PRESENT) {
        return st == STORE_ABSENT;
    }
    FILE *f = fopen(p, "r");
    if (f == NULL) {
        return false;
    }
    char buf[192];
    size_t rd = fread(buf, 1, sizeof(buf) - 1, f);
    buf[rd] = '\0';
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) {
        return false;
    }
    err_class_t cls;
    int64_t ts;
    bool ts_valid;
    int attempts;
    uint32_t origin_fp;
    bool has_origin;
    out->exists = true;
    out->pr = err_state_parse(buf, &cls, &ts, &ts_valid, &attempts, &origin_fp, &has_origin);
    if (out->pr == ERR_PARSE_STRUCTURED) {
        out->disp = err_disposition(cls, ts, ts_valid, origin_fp, has_origin,
                                    (int64_t)time(NULL), svc_time_is_valid(),
                                    RETRY_COOLDOWN_S, svc_inkscriptio_server_fp());
    }
    return true;
}

// Prepis zamerne smazany (txt=off) / .inf poskozeny, takze to nevime.
// false = .inf ted nejde precist.
static bool read_txt_off(const char *wav_name, bool *txt_off, bool *inf_bad)
{
    char v[8];
    store_inf_status_t st = svc_store_inf_get(wav_name, "txt", v, sizeof(v));
    *inf_bad = (st == STORE_INF_BAD);
    *txt_off = (st == STORE_INF_OK && strcmp(v, "off") == 0);
    return st != STORE_INF_IO_ERROR;
}

// Ma dany .wav vysledek k preskoceni ve scanu? CISTY PREDIKAT - ZADNA mutace
// (zadny unlink; mazani stale .err resi step_one). .txt existuje -> true
// (hotovo, kontroluje se PRVNI). Zamerne smazany prepis nebo necitelny .inf ->
// true (sama se neodesle). Jinak podle .err:
//   STRUCTURED -> PARKED/COOLING -> true (nezpracovavat),
//                 RETRY -> false (zpet do pending, .err zustava),
//                 ON_WEB -> true (vyrizeno, prepis je na webu).
//   LEGACY/MALFORMED -> false (konzervativne retry).
// Zadny .txt/.err -> false (pending). Kartu nejde cist -> true a *unknown (ted
// nic nedelat, rozhodne pristi scan; displej ukaze chybu karty).
static bool has_result(const char *wav_name, bool *unknown)
{
    store_state_t txt = svc_store_sibling_state(wav_name, STORE_TXT);
    *unknown = (txt == STORE_IO_ERROR);
    if (txt != STORE_ABSENT) {
        return true;
    }
    bool txt_off, inf_bad;
    if (!read_txt_off(wav_name, &txt_off, &inf_bad)) {
        *unknown = true;
        return true;
    }
    if (txt_off || inf_bad) {
        return true;
    }
    err_info_t e;
    if (!read_err(wav_name, &e)) {
        *unknown = true;
        return true;
    }
    return e.exists && e.pr == ERR_PARSE_STRUCTURED && e.disp != ERR_DISPOSITION_RETRY;
}

// ---------------- Read accessory pro browse UI (T5a) ----------------

// Povoleny jen validni job basename (rec_/task_ + NNNN + .wav). job_index_parse
// je striktni: odmita '/', '..', spatnou priponu i nespravny pocet cislic.
static bool job_name_ok(const char *name)
{
    return name != NULL &&
           (job_index_parse(name, "rec_") >= 0 || job_index_parse(name, "task_") >= 0);
}

job_ui_state_t svc_jobs_item_state(const char *name)
{
    if (!job_name_ok(name)) {
        return JOB_UI_PENDING;   // neplatny vstup: konzervativne (zadny stav)
    }
    bool has_txt = svc_store_sibling_state(name, STORE_TXT) == STORE_PRESENT;
    bool txt_off = false, inf_bad = false;
    if (!has_txt) {
        inf_bad = !read_txt_off(name, &txt_off, &inf_bad) || inf_bad;   // nevime = neposila se
    }
    err_info_t e;
    (void)read_err(name, &e);    // necitelny = jako by nebyl
    return job_ui_state(has_txt, txt_off, inf_bad, e.exists, e.pr, e.disp);
}

#define HAS_WAV      1
#define HAS_TXT      2
#define HAS_WAV_TIME 4      // time[] is the time of the audio, else of the transcript

typedef struct {
    uint32_t time[JOB_SLOTS];
    uint8_t  has[JOB_SLOTS];
} present_t;

static bool present_cb(const store_ent_t *e, void *ctx)
{
    present_t *p = ctx;
    int slot = (int)e->id.kind * JOB_PER_KIND + e->id.index;
    p->has[slot] |= (e->ext == STORE_WAV) ? HAS_WAV : HAS_TXT;
    if (e->ext == STORE_WAV && e->mtime != 0) {
        p->has[slot] |= HAS_WAV_TIME;
        p->time[slot] = (uint32_t)e->mtime;
    } else if (!(p->has[slot] & HAS_WAV_TIME)) {
        p->time[slot] = (uint32_t)e->mtime;
    }
    return true;
}

// Status and date of a chosen item. The date of the audio wins, then the one
// saved when the audio was deleted, then the date of the transcript.
static void fill_item(svc_jobs_item_t *it, uint8_t has, uint32_t time)
{
    it->has_txt = (has & HAS_TXT) != 0;
    it->date_from_wav = (has & HAS_WAV_TIME) != 0;
    it->date = (time_t)time;
    char v[24];
    if (!it->date_from_wav &&
        svc_store_inf_get(it->name, "date", v, sizeof(v)) == STORE_INF_OK && v[0] != '\0') {
        long long t = strtoll(v, NULL, 10);     // unix time (UTC)
        if (t > 0) {
            it->date = (time_t)t;
        }
    }
    it->state = it->has_txt ? JOB_UI_DONE : svc_jobs_item_state(it->name);
}

int svc_jobs_list(uint16_t type_id, svc_jobs_item_t *out, int cap, bool (*stop)(void))
{
    if (out == NULL || cap <= 0) {
        return 0;
    }
    present_t *p = heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM);
    if (p == NULL) {
        ESP_LOGE(TAG, "list: no memory");
        return 0;
    }
    (void)svc_store_scan(STORE_WAV, present_cb, p);
    (void)svc_store_scan(STORE_TXT, present_cb, p);

    int n = 0;
    for (int pos = 0; pos < JOB_SLOTS && n < cap; pos++) {
        int slot = job_slot_order(pos);
        if (p->has[slot] == 0) {
            continue;
        }
        if (stop != NULL && stop()) {
            n = -1;
            break;
        }
        svc_jobs_item_t *it = &out[n];
        it->index = slot % JOB_PER_KIND;
        snprintf(it->name, sizeof(it->name), "%s%04d.wav",
                 slot < JOB_PER_KIND ? "rec_" : "task_", it->index);
        if (svc_types_of(it->name) != type_id) {
            continue;
        }
        fill_item(it, p->has[slot], p->time[slot]);
        n++;
    }
    heap_caps_free(p);
    return n;
}

static int read_txt_chunk(const char *name, size_t offset, char *buf, size_t cap)
{
    if (offset > (size_t)LONG_MAX) {
        return -1;   // fseek bere long -> chran pred pretecenim castu
    }
    if (cap > 0) {
        buf[0] = '\0';
    }
    char path[STORE_PATH_MAX];
    if (!svc_store_sibling_path(name, STORE_TXT, path, sizeof(path))) {
        return -1;
    }
    errno = 0;
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return (errno == ENOENT) ? 0 : -1;   // chybejici .txt = 0, jina chyba = -1
    }
    if (fseek(f, (long)offset, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    size_t rd = fread(buf, 1, cap - 1, f);
    if (rd < cap - 1 && ferror(f)) {   // kratke cteni z chyby (ne EOF) = -1
        fclose(f);
        return -1;
    }
    buf[rd] = '\0';
    fclose(f);
    return (int)rd;   // 0 = EOF / za koncem souboru
}

int svc_jobs_read_txt_chunk(const char *name, size_t offset, char *buf, size_t cap)
{
    if (!job_name_ok(name) || buf == NULL || cap == 0 || !svc_store_use_begin(name)) {
        return -1;   // neplatny vstup, nebo se nahravka prave maze
    }
    int r = read_txt_chunk(name, offset, buf, cap);
    svc_store_use_end(name);
    return r;
}

// ---------------- Pomocne: .job I/O ----------------

// origin_fp/has_origin: NULL-safe; oznacuji server_fp platny pri uploadu (Task 3
// resi mismatch-invalidaci proti aktualnimu svc_inkscriptio_server_fp()).
static void read_job(const char *jobp, char *id, size_t idlen, int *attempts,
                     uint32_t *origin_fp, bool *has_origin)
{
    id[0] = '\0';
    *attempts = 0;
    if (origin_fp != NULL) {
        *origin_fp = 0;
    }
    if (has_origin != NULL) {
        *has_origin = false;
    }
    FILE *f = fopen(jobp, "r");
    if (f == NULL) {
        return;
    }
    char buf[192];
    size_t rd = fread(buf, 1, sizeof(buf) - 1, f);
    buf[rd] = '\0';
    fclose(f);
    job_state_parse(buf, id, idlen, JOB_ATTEMPT_CAP, attempts, origin_fp, has_origin);
}

static esp_err_t write_job(const char *jobp, const char *id, int attempts)
{
    char buf[192];
    int n = job_state_serialize(id, attempts, svc_inkscriptio_server_fp(), buf, sizeof(buf));
    if (n < 0) {
        return ESP_FAIL;
    }
    return fsutil_write_atomic(jobp, buf, (size_t)n);
}

// ---------------- RAM due-table ----------------

static due_slot_t *due_find(const char *name)
{
    for (int i = 0; i < MAX_PENDING; i++) {
        if (s_due[i].name[0] != '\0' && strcasecmp(s_due[i].name, name) == 0) {
            return &s_due[i];
        }
    }
    return NULL;
}

static due_slot_t *due_get(const char *name)
{
    due_slot_t *s = due_find(name);
    if (s != NULL) {
        return s;
    }
    for (int i = 0; i < MAX_PENDING; i++) {
        if (s_due[i].name[0] == '\0') {
            strlcpy(s_due[i].name, name, sizeof(s_due[i].name));
            s_due[i].due_us = 0;
            s_due[i].poll_iter = 0;
            s_due[i].dup = false;
            return &s_due[i];
        }
    }
    return NULL;   // nemelo by nastat (kapacita = MAX_PENDING = kapacita scanu)
}

static int64_t due_lookup(const char *name)
{
    due_slot_t *s = due_find(name);
    return (s != NULL) ? s->due_us : 0;   // 0 = due now (nekrokovany job)
}

static void drop_due(const char *name)
{
    due_slot_t *s = due_find(name);
    if (s != NULL) {
        s->name[0] = '\0';
    }
}

// Uvolni sloty jobu, ktere uz nejsou v aktualnim pending seznamu.
static void gc_due_table(char names[][JOB_NAME_MAX], int n)
{
    for (int i = 0; i < MAX_PENDING; i++) {
        if (s_due[i].name[0] == '\0') {
            continue;
        }
        bool found = false;
        for (int k = 0; k < n; k++) {
            if (strcasecmp(s_due[i].name, names[k]) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            s_due[i].name[0] = '\0';
        }
    }
}

// Nastavi due na "za ms (+jitter)" od now, poll_iter zachova.
static void schedule_after(const char *name, int64_t base_now, int ms)
{
    due_slot_t *s = due_get(name);
    if (s != NULL) {
        s->due_us = base_now + ms_to_us(with_jitter(ms));
    }
}

// ---------------- Scan pending (nejstarsich MAX_PENDING) ----------------

typedef struct {
    char (*names)[JOB_NAME_MAX];
    int  n;
    int  total;
    int  unknown;    // kolik nahravek nejde kvuli chybe cteni posoudit
    char active[STORE_PATH_MAX];
} pending_ctx_t;

static bool pending_cb(const store_ent_t *e, void *ctx)
{
    pending_ctx_t *c = ctx;
    char full[STORE_PATH_MAX];
    if (!svc_store_file_path(e->name, full, sizeof(full)) || strcasecmp(full, c->active) == 0) {
        return true;   // prave se nahrava
    }
    bool unknown;
    if (has_result(e->name, &unknown)) {
        c->unknown += unknown;
        return true;   // uz vyrizeno (nebo nevime)
    }
    c->total++;
    if (c->n < MAX_PENDING) {
        strlcpy(c->names[c->n++], e->name, JOB_NAME_MAX);
        return true;
    }
    // tabulka plna -> udrz nejstarsich: nahrad nejvetsi, kdyz je novy mensi
    int mx = 0;
    for (int i = 1; i < c->n; i++) {
        if (strcasecmp(c->names[i], c->names[mx]) > 0) {
            mx = i;
        }
    }
    if (strcasecmp(e->name, c->names[mx]) < 0) {
        strlcpy(c->names[mx], e->name, JOB_NAME_MAX);
    }
    return true;
}

// Naplni names[] az MAX_PENDING lexikograficky nejmensimi (=nejstarsimi) jmeny
// nahravek bez vysledku, mimo s_active. total = celkovy pocet pending. Vraci n,
// -1 kdyz SD nejde cist. *card_error = neco na karte neslo precist.
static int scan_pending(char names[][JOB_NAME_MAX], int *total, bool *card_error)
{
    pending_ctx_t c = { .names = names, .n = 0, .total = 0 };
    active_snapshot(c.active, sizeof(c.active));
    bool ok = svc_store_scan(STORE_WAV, pending_cb, &c);
    *total = ok ? c.total : 0;
    *card_error = !ok || c.unknown > 0;
    if (c.unknown > 0) {
        ESP_LOGE(TAG, "scan: u %d nahravek nejde kvuli karte zjistit stav", c.unknown);
    }
    return ok ? c.n : -1;
}

// ---------------- Terminal .err ----------------

// Zapise strukturovany .err (class/ts/ts_valid/attempts/origin_fp); .job
// smaze JEN kdyz .err vznikl. Jinak necha .job -> retry. Log ASCII bez tajemstvi.
static void write_err_and_cleanup(const char *name, const char *jobp,
                                  const char *errp, err_class_t cls,
                                  int attempts, int64_t t)
{
    bool dup = (cls == ERR_CLASS_DUPLICATE);
    int64_t ts = (int64_t)time(NULL);
    bool tsv = svc_time_is_valid();
    uint32_t ofp = svc_inkscriptio_server_fp();
    char body[128];
    int bl = err_state_serialize(cls, ts, tsv, attempts, ofp, body, sizeof(body));
    if (bl > 0 && fsutil_write_atomic(errp, body, (size_t)bl) == ESP_OK) {
        unlink(jobp);
        drop_due(name);
        ESP_LOGW(TAG, "err %s class=%s attempts=%d", name, err_class_str(cls), attempts);
        // i18n: max=22
        ui_set_activity(dup ? _("ON THE WEB") : _("ERROR"), dup ? UI_ACT_WAIT : UI_ACT_ERROR);
        vTaskDelay(pdMS_TO_TICKS(1500));
        ui_set_activity("", UI_ACT_WAIT);
    } else {
        // .err nevznikl -> NEmazat .job -> zkus .err zapsat priste
        schedule_after(name, t, job_backoff_ms(attempts, BACKOFF_BASE_MS, BACKOFF_CAP_MS));
        due_slot_t *s = due_find(name);
        if (dup && s != NULL) {
            s->dup = true;   // priste jen zapsat .err, WAV uz neposilat
        }
    }
}

// Docasna prekazka (429 / vypnute API): polozku odloz, na SD nic nemen a pokus
// nezapocitavej. Prehodnoti se nejpozdeji za HOLD_RECHECK_MS (bez site), aby
// necekala na stary termin, kdyz se mezitim ukaze, ze API zase bezi.
static void hold_item(const char *name, bool is_upload)
{
    int64_t t = now_us();   // cerstvy cas: upload mohl trvat minuty
    int64_t until = net_hold_until(&s_hold, is_upload, t);
    int64_t recheck = t + ms_to_us(HOLD_RECHECK_MS);
    due_slot_t *s = due_get(name);
    if (s != NULL) {
        s->due_us = (until > 0 && until < recheck) ? until : recheck;
    }
    // i18n: max=22
    ui_set_activity(s_hold.disabled ? _("API OFF") : _("SERVER LIMIT"), UI_ACT_WAIT);
}

// Spolecna vetev selhani pollu (transport/UNKNOWN/.txt chybi): attempts++, cap -> .err.
static void poll_failure(const char *name, const char *jobp, const char *errp,
                         const char *id, int attempts, int64_t t, err_class_t cls)
{
    attempts++;
    write_job(jobp, id, attempts);   // best-effort (selhani viz spec sekce 5.3)
    if (job_should_give_up(attempts, JOB_ATTEMPT_CAP)) {
        write_err_and_cleanup(name, jobp, errp, cls, attempts, t);
    } else {
        schedule_after(name, t, job_backoff_ms(attempts, BACKOFF_BASE_MS, BACKOFF_CAP_MS));
    }
}

// ---------------- Jedna akce (upload NEBO jeden poll) ----------------

// Uklid stareho .err (polozka presla v has_result() do RETRY). Az kdyz je znamy
// vysledek pokusu - pri docasne prekazce (hold) se na SD nic nemeni. Selhani
// unlinku je nefatalni, vyhodnoti se znovu pri dalsim scanu.
static void clear_stale_err(const char *name, const char *errp)
{
    if (svc_store_state(errp) == STORE_PRESENT && unlink(errp) != 0) {
        ESP_LOGW(TAG, "%s: stale .err unlink failed (errno=%d) - nechavam", name, errno);
    }
}

// Vraci true, kdyz sahla na sit (worker pak drzi rozestup mezi dotazy).
static bool step_one(const char *name)
{
    char wav[STORE_PATH_MAX];
    char jobp[STORE_PATH_MAX];
    char txtp[STORE_PATH_MAX];
    char errp[STORE_PATH_MAX];
    if (!svc_store_sibling_path(name, STORE_WAV, wav, sizeof(wav)) ||
        !svc_store_sibling_path(name, STORE_JOB, jobp, sizeof(jobp)) ||
        !svc_store_sibling_path(name, STORE_TXT, txtp, sizeof(txtp)) ||
        !svc_store_sibling_path(name, STORE_ERR, errp, sizeof(errp))) {
        return false;   // nenastane (jmena jdou ze svc_store_scan)
    }
    // Kartu ted nejde cist: nevime, jestli uz prepis nebo .job neexistuje.
    if (svc_store_state(txtp) != STORE_ABSENT || svc_store_state(jobp) == STORE_IO_ERROR) {
        schedule_after(name, now_us(), BACKOFF_BASE_MS);
        return false;
    }

    due_slot_t *slot = due_find(name);
    if (slot != NULL && slot->dup) {
        write_err_and_cleanup(name, jobp, errp, ERR_CLASS_DUPLICATE, 1, now_us());
        return false;
    }

    char id[128] = "";
    int attempts = 0;
    uint32_t jfp = 0;
    bool jhas = false;
    read_job(jobp, id, sizeof(id), &attempts, &jfp, &jhas);
    // Config-change re-enable: .job z jineho serveru/API (origin_fp mismatch)
    // nebo legacy .job (bez origin_fp) -> re-upload. Stejnemu klici server podle
    // device_id+recording_id vrati puvodni job_id, jinemu 409 duplicate.
    bool stale_fp = !jhas || jfp != svc_inkscriptio_server_fp();
    bool stale_job = (id[0] != '\0') && stale_fp;
    if (stale_fp) {
        attempts = 0;   // pokusy patrily jinemu serveru/API nebo staremu jobu
    }
    bool is_upload = (id[0] == '\0') || stale_job;

    // Spolecne cekani - jeste PRED jakoukoli zmenou na SD.
    if (net_hold_until(&s_hold, is_upload, now_us()) > 0) {
        hold_item(name, is_upload);
        return false;
    }
    if (is_upload && s_hold.disabled) {
        // API bylo vypnute: nejdriv levny dotaz, at se zbytecne neposila cely WAV.
        svc_err_class_t pc = SVC_ERRC_NONE;
        (void)svc_inkscriptio_ping(&pc);
        if (!net_hold_probe(&s_hold, pc, now_us())) {
            hold_item(name, is_upload);
            return true;
        }
    }

    if (stale_job) {
        ESP_LOGW(TAG, "%s: .job %s -> re-upload", name,
                 jhas ? "z jineho serveru/API (origin_fp)" : "bez origin_fp (legacy)");
        id[0] = '\0';   // soubor prepise az vysledek uploadu (pri cekani zustane)
    }

    int64_t t = now_us();
    svc_err_class_t ec = SVC_ERRC_NONE;

    if (svc_inkscriptio_provider() == SVC_PROVIDER_OPENAI) {
        // ---- Synchronni provider: jeden pozadavek = upload + prepis ----
        // Zadne job_id a zadny poll. .job nese jen pocet pokusu. (.job s cizim
        // job_id z InkScriptio vyse zahodil origin_fp mismatch.)
        if (id[0] != '\0') {
            unlink(jobp);   // id se stejnym fp u sync providera nedava smysl
            attempts = 0;
        }
        ui_set_activity(_("TRANSCRIBING"), UI_ACT_WAIT);   // i18n: max=22
        svc_wifi_set_high_throughput(true);
        esp_err_t r = svc_inkscriptio_transcribe_sync(wav, txtp, sync_body_sent, &ec);
        int64_t done = now_us();   // odklad se pocita od konce (cekani je dlouhe)
        // 429 (too many requests, or no credit left at OpenAI) passes with time:
        // the queue waits, the attempt does not count and the card stays as it is.
        if (r != ESP_OK &&
            job_failure_action(ec, true, attempts + 1, JOB_ATTEMPT_CAP) == JOB_ACT_HOLD) {
            net_hold_fail(&s_hold, ec, true, done);
            hold_item(name, true);
            return true;
        }
        clear_stale_err(name, errp);
        if (r == ESP_OK && svc_store_state(txtp) != STORE_ABSENT) {
            net_hold_ok(&s_hold, true);
            note_via(name, "openai");
            unlink(jobp);
            drop_due(name);
            ESP_LOGI(TAG, "prepis hotov -> %s", txtp);
            ui_set_activity(_("DONE"), UI_ACT_OK);   // i18n: max=22
            vTaskDelay(pdMS_TO_TICKS(1500));
            ui_set_activity("", UI_ACT_WAIT);
            return true;
        }
        attempts++;
        write_job(jobp, "", attempts);   // best-effort
        // 4xx = server pozadavek odmitl (spatny token/model, prilis velky soubor):
        // opakovani nepomuze -> rovnou zaparkovat do zmeny configu.
        if (ec == SVC_ERRC_HTTP_4XX || job_should_give_up(attempts, JOB_ATTEMPT_CAP)) {
            write_err_and_cleanup(name, jobp, errp, map_svc_err(ec), attempts, done);
        } else {
            schedule_after(name, done, job_backoff_ms(attempts, BACKOFF_BASE_MS, BACKOFF_CAP_MS));
        }
        ui_set_activity("", UI_ACT_WAIT);
        return true;
    }

    if (id[0] == '\0') {
        // ---- NEW / upload retry ----
        // Starsi nahravky rid nemaji -> posilaji se pod nazvem souboru jako drive.
        // Necitelny .inf ale neznamena "nema": pod jinym oznacenim by server
        // nahravku priste nepoznal -> radeji pockat.
        char rid[64];
        store_inf_status_t rst = svc_store_inf_get(name, "rid", rid, sizeof(rid));
        if (rst == STORE_INF_BAD || rst == STORE_INF_IO_ERROR) {
            schedule_after(name, now_us(), BACKOFF_BASE_MS);
            return false;
        }
        // Tag and retention come from the recording itself, so every retry asks
        // for the same thing no matter what happened to its type since.
        upload_policy_t pol;
        if (!svc_types_upload_policy(name, svc_inkscriptio_keeps_audio(), &pol)) {
            schedule_after(name, now_us(), BACKOFF_BASE_MS);
            return false;
        }
        ui_set_activity(_("SENDING"), UI_ACT_WAIT);   // i18n: max=22
        char newid[128] = "";
        // Upload = objemny prenos (radove MB) -> radio bez power save jen po dobu
        // uploadu (modem sleep jinak propustnost nekolikanasobne snizi).
        svc_wifi_set_high_throughput(true);
        esp_err_t r = svc_inkscriptio_upload(wav, rid, NULL, pol.tag, pol.keep,
                                             newid, sizeof(newid), &ec);
        svc_wifi_set_high_throughput(false);
        t = now_us();   // backoff az od konce uploadu (muze trvat minuty)
        if (r == ESP_OK) {
            net_hold_ok(&s_hold, true);
            clear_stale_err(name, errp);
            note_accepted(name, newid, pol.keep);   // pred .job: ten po dokonceni zmizi
            // upload OK -> RESET attempts (poll faze ma cerstvy CAP)
            if (write_job(jobp, newid, 0) == ESP_OK) {
                schedule_after(name, t, POLL_BASE_MS);   // pollni brzy
                due_slot_t *s = due_find(name);
                if (s != NULL) {
                    s->poll_iter = 0;
                }
            } else {
                // .job se nezapsal -> id neni durable -> priste re-upload (dedup)
                schedule_after(name, t, BACKOFF_BASE_MS);
            }
            ESP_LOGI(TAG, "uploaded %s job=%s", name, newid);
            return true;
        }
        switch (job_failure_action(ec, true, attempts + 1, JOB_ATTEMPT_CAP)) {
            case JOB_ACT_HOLD:
                net_hold_fail(&s_hold, ec, true, now_us());
                hold_item(name, true);
                break;
            case JOB_ACT_DUPLICATE:
                net_hold_ok(&s_hold, true);
                ESP_LOGW(TAG, "%s: server nahravku uz ma pod jinym klicem - prepis je na webu", name);
                write_err_and_cleanup(name, jobp, errp, ERR_CLASS_DUPLICATE, attempts + 1, t);
                break;
            case JOB_ACT_GIVE_UP:
                attempts++;
                write_job(jobp, "", attempts);   // best-effort
                write_err_and_cleanup(name, jobp, errp, map_svc_err(ec), attempts, t);
                break;
            default:
                clear_stale_err(name, errp);
                attempts++;
                write_job(jobp, "", attempts);   // best-effort
                schedule_after(name, t, job_backoff_ms(attempts, BACKOFF_BASE_MS, BACKOFF_CAP_MS));
                break;
        }
        return true;
    }

    // ---- POLLING ----
    ui_set_activity(_("TRANSCRIBING"), UI_ACT_WAIT);   // i18n: max=22
    svc_transcribe_status_t st = SVC_TRANSCRIBE_UNKNOWN;
    esp_err_t r = svc_inkscriptio_poll(id, &st, txtp, &ec);
    if (r != ESP_OK) {
        if (job_failure_action(ec, false, attempts + 1, JOB_ATTEMPT_CAP) == JOB_ACT_HOLD) {
            net_hold_fail(&s_hold, ec, false, now_us());
            hold_item(name, false);
        } else {
            clear_stale_err(name, errp);
            poll_failure(name, jobp, errp, id, attempts, t, map_svc_err(ec));
        }
        return true;
    }
    net_hold_ok(&s_hold, false);
    clear_stale_err(name, errp);
    if (st == SVC_TRANSCRIBE_DONE) {
        // .txt realne existuje (i 0 bajtu = validni). Zapis prosel, takze chyba
        // cteni neni duvod pocitat neuspesny pokus - rozhodne az pristi scan.
        if (svc_store_state(txtp) != STORE_ABSENT) {
            note_via(name, "ink");
            unlink(jobp);
            drop_due(name);
            ESP_LOGI(TAG, "prepis hotov -> %s", txtp);
            ui_set_activity(_("DONE"), UI_ACT_OK);   // i18n: max=22
            vTaskDelay(pdMS_TO_TICKS(1500));
            ui_set_activity("", UI_ACT_WAIT);
        } else {
            poll_failure(name, jobp, errp, id, attempts, t, ERR_CLASS_WRITE);
        }
        return true;
    }
    if (st == SVC_TRANSCRIBE_ERROR) {
        write_err_and_cleanup(name, jobp, errp, ERR_CLASS_SERVER, attempts, t);
        return true;
    }
    if (st == SVC_TRANSCRIBE_QUEUED || st == SVC_TRANSCRIBE_PROCESSING) {
        due_slot_t *s = due_get(name);
        if (s != NULL) {
            s->poll_iter++;
            s->due_us = t + ms_to_us(with_jitter(
                job_poll_cadence_ms(s->poll_iter, POLL_BASE_MS, POLL_CAP_MS)));
        }
        return true;
    }
    // SVC_TRANSCRIBE_UNKNOWN = soft chyba -> pocita do CAP
    poll_failure(name, jobp, errp, id, attempts, t, ERR_CLASS_TRANSPORT);
    return true;
}

// Krok pod rezervaci nahravky. Od vyberu (scan) mohlo ubehnout nekolik sekund a
// nahravka mohla byt mezitim smazana nebo dostat txt=off -> pred jakymkoli
// zapisem nebo siti se overi znovu.
static bool run_step(const char *name)
{
    if (!svc_store_use_begin(name)) {   // prave se maze
        schedule_after(name, now_us(), BACKOFF_BASE_MS);
        return false;
    }
    bool used_net = false;
    bool unknown = false;
    store_state_t wav = svc_store_sibling_state(name, STORE_WAV);
    if (wav == STORE_PRESENT && !has_result(name, &unknown)) {
        used_net = step_one(name);
        if (svc_store_sibling_state(name, STORE_TXT) == STORE_PRESENT) {
            atomic_fetch_add(&s_gen, 1);
        }
    } else if (wav == STORE_IO_ERROR || unknown) {
        schedule_after(name, now_us(), BACKOFF_BASE_MS);
    } else {
        drop_due(name);
    }
    svc_store_use_end(name);
    return used_net;
}

// ---------------- Mazani a novy prepis ----------------

bool svc_jobs_view(const char *wav_name, del_view_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!job_name_ok(wav_name)) {
        return false;
    }
    time_t wt = 0, tt = 0;
    store_state_t w = svc_store_stat(wav_name, STORE_WAV, &out->wav_size, &wt);
    store_state_t t = svc_store_stat(wav_name, STORE_TXT, &out->txt_size, &tt);
    store_state_t l = svc_store_leftover(wav_name);
    out->wav = (w == STORE_PRESENT);
    out->txt = (t == STORE_PRESENT);
    out->wav_time = (uint32_t)wt;
    out->txt_time = (uint32_t)tt;
    out->leftover = (l == STORE_PRESENT);

    bool txt_off;
    err_info_t e;
    bool inf_ok = read_txt_off(wav_name, &txt_off, &out->inf_bad);
    bool err_ok = read_err(wav_name, &e);
    out->io_error = w == STORE_IO_ERROR || t == STORE_IO_ERROR || l == STORE_IO_ERROR ||
                    !inf_ok || !err_ok;
    out->state = job_ui_state(out->txt, txt_off, out->inf_bad || !inf_ok, e.exists, e.pr, e.disp);

    char via[12];
    out->openai = svc_store_inf_get(wav_name, "via", via, sizeof(via)) == STORE_INF_OK &&
                  strcmp(via, "openai") == 0;
    out->no_server = !s_ready;
    jobs_lock();
    out->busy = s_active[0] != '\0' || (s_step_busy && strcasecmp(s_step_name, wav_name) == 0);
    jobs_unlock();
    return true;
}

uint32_t svc_jobs_stamp(const char *wav_name, const del_view_t *v)
{
    store_id_t id;
    store_ext_t ext;
    return store_name_parse(wav_name, &id, &ext) ? del_stamp(v, id, s_boot_nonce) : 0;
}

// Zmena souboru nahravky; vola se s vyhradni rezervaci a overenym stavem.
typedef svc_del_result_t (*change_fn_t)(const char *name, const del_view_t *v, int arg);

// Jedine misto, kde se zamky pro zmenu berou i vraceji.
static svc_del_result_t change(const char *name, uint32_t stamp, change_fn_t fn, int arg)
{
    if (!job_name_ok(name) || s_lock == NULL) {
        return SVC_DEL_REFUSED;
    }
    jobs_lock();
    bool free_now = !s_dispatch_disabled && !s_del_busy && s_active[0] == '\0';
    if (free_now) {
        s_del_busy = true;
    }
    jobs_unlock();
    if (!free_now) {
        return SVC_DEL_BUSY;
    }

    svc_del_result_t r = SVC_DEL_BUSY;
    if (svc_store_excl_begin(name, DEL_WAIT_MS)) {
        del_view_t v;
        if (!svc_store_card_ok() || !hal_storage_sdcard_alive() ||
            !svc_jobs_view(name, &v) || v.io_error) {
            r = SVC_DEL_IO;
        } else if (svc_jobs_stamp(name, &v) != stamp) {
            r = SVC_DEL_CHANGED;
        } else {
            v.busy = false;     // vyhradni rezervace = uz s ni nikdo nepracuje
            r = fn(name, &v, arg);
            atomic_fetch_add(&s_gen, 1);
        }
        svc_store_excl_end(name);
    }
    jobs_lock();
    s_del_busy = false;
    jobs_unlock();
    svc_jobs_notify();
    return r;
}

static bool remove_file(const char *name, store_ext_t ext)
{
    char p[STORE_PATH_MAX];
    if (ext == STORE_INF) {
        return svc_store_inf_remove(name);
    }
    return svc_store_sibling_path(name, ext, p, sizeof(p)) &&
           (unlink(p) == 0 || errno == ENOENT);
}

static svc_del_result_t do_delete(const char *name, const del_view_t *v, int what)
{
    store_ext_t order[5];
    int n = del_order((del_what_t)what, order);
    if (n == 0 || (del_allowed(v) & (unsigned)what) == 0) {
        return SVC_DEL_REFUSED;
    }
    if (what == DEL_TXT) {
        // Bez znacky by si fronta prepis stahla znovu.
        const char *const kv[][2] = { { "txt", "off" } };
        if (!svc_store_inf_set(name, kv, 1)) {
            return SVC_DEL_IO;
        }
    } else if (what == DEL_WAV) {
        // Udaje o zvuku pro seznam; kdyz to nejde (plna karta), maze se i tak.
        char date[16], size[16];
        snprintf(date, sizeof(date), "%lu", (unsigned long)v->wav_time);
        snprintf(size, sizeof(size), "%lu", (unsigned long)v->wav_size);
        const char *const kv[][2] = { { "size", size }, { "date", date } };
        if (!svc_store_inf_set(name, kv, v->wav_time != 0 ? 2 : 1) ||
            !svc_store_copy_time(name)) {
            ESP_LOGW(TAG, "%s: datum nahravky se nepodarilo prevzit", name);
        }
    }
    for (int i = 0; i < n; i++) {
        if (!remove_file(name, order[i])) {
            ESP_LOGE(TAG, "%s: mazani skoncilo u kroku %d/%d (errno=%d)", name, i + 1, n, errno);
            return SVC_DEL_IO;
        }
    }
    ESP_LOGI(TAG, "smazano %s (%s)", name, what == DEL_ALL ? "vse" :
             what == DEL_WAV ? "zvuk" : "prepis");
    return SVC_DEL_OK;
}

svc_del_result_t svc_jobs_delete(const char *wav_name, del_what_t what, uint32_t stamp)
{
    return change(wav_name, stamp, do_delete, (int)what);
}

static svc_del_result_t do_retry(const char *name, const del_view_t *v, int arg)
{
    (void)arg;
    if (!v->wav || v->txt || v->leftover || v->inf_bad || v->state != JOB_UI_NO_TXT) {
        return SVC_DEL_REFUSED;
    }
    const char *const kv[][2] = { { "txt", NULL } };
    return svc_store_inf_set(name, kv, 1) ? SVC_DEL_OK : SVC_DEL_IO;
}

svc_del_result_t svc_jobs_retry_txt(const char *wav_name, uint32_t stamp)
{
    return change(wav_name, stamp, do_retry, 0);
}

// ---------------- Worker ----------------

// Atomicky: smi worker zacit dalsi krok? true -> nastavi s_step_busy a je nutne
// pozdeji zavolat end_step(). false -> dispatch zakazan (prepare_sleep) nebo bezi nahravka.
static bool try_begin_step(const char *name)
{
    bool ok = false;
    jobs_lock();
    if (!s_dispatch_disabled && s_active[0] == '\0') {
        s_step_busy = true;
        strlcpy(s_step_name, name, sizeof(s_step_name));
        ok = true;
    }
    jobs_unlock();
    return ok;
}

static void end_step(void)
{
    jobs_lock();
    s_step_busy = false;
    s_step_name[0] = '\0';
    jobs_unlock();
}

static void worker_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "worker (bounded scheduler) running (ready=%d)", s_ready);
    int64_t last_dispatch = 0;
    bool warned_overflow = false;
    bool card_error_shown = false;

    while (true) {
        // Nahravani ma prednost.
        if (!active_is_empty()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (!s_ready) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_WAIT_MS));
            continue;
        }

        int total = 0;
        bool card_error = false;
        int n = scan_pending(s_names, &total, &card_error);
        // Bez hlasky by fronta vypadala prazdna a nahravky by tise cekaly.
        if (card_error) {
            ui_set_activity(_("CARD ERROR"), UI_ACT_ERROR);   // i18n: max=22
        } else if (card_error_shown) {
            ui_set_activity("", UI_ACT_WAIT);
        }
        card_error_shown = card_error;
        if (n < 0) {
            // SD docasne necitelna: nechat due-table (drzi i nezapsane duplicate)
            s_waiting = false;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_WAIT_MS));
            continue;
        }
        ui_set_pending(total);
        if (total > MAX_PENDING) {
            if (!warned_overflow) {
                ESP_LOGW(TAG, "pending %d > %d, prebytek odlozen", total, MAX_PENDING);
                warned_overflow = true;
            }
        } else {
            warned_overflow = false;
        }
        gc_due_table(s_names, n);

        if (n == 0) {
            s_waiting = false;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_WAIT_MS));
            continue;
        }

        int64_t t = now_us();
        int64_t soonest = INT64_MAX;
        for (int i = 0; i < n; i++) {
            s_entries[i].name = s_names[i];
            int64_t due = due_lookup(s_names[i]);
            s_entries[i].due_us = due;
            if (due > t && due < soonest) {
                soonest = due;
            }
        }

        int idx = job_pick_due(s_entries, n, t);
        if (idx < 0) {
            // vse v backoffu -> spi do nejblizsiho due (max IDLE_WAIT)
            int64_t wait_ms = (soonest == INT64_MAX) ? IDLE_WAIT_MS : (soonest - t) / 1000;
            if (wait_ms < 1) {
                wait_ms = 1;
            }
            if (wait_ms > IDLE_WAIT_MS) {
                wait_ms = IDLE_WAIT_MS;
            }
            s_waiting = svc_wifi_is_connected() && wait_ms <= WAITING_MS;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
            continue;
        }

        if (!svc_wifi_is_connected()) {
            ui_set_activity(_("NO NETWORK"), UI_ACT_ERROR);   // i18n: max=22
            s_waiting = false;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(WIFI_WAIT_MS));
            continue;
        }

        s_waiting = true;
        // globalni spacing mezi sitovymi dispatchi (anti-burst po rebootu)
        if (last_dispatch != 0) {
            int64_t spent_ms = (now_us() - last_dispatch) / 1000;
            if (spent_ms < DISPATCH_SPACING_MS) {
                vTaskDelay(pdMS_TO_TICKS(DISPATCH_SPACING_MS - (int)spent_ms));
            }
        }
        if (!try_begin_step(s_names[idx])) {
            // dispatch zakazan (prepare_sleep) nebo bezi nahravka -> pockej
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(WIFI_WAIT_MS));
            continue;
        }
        bool used_net = run_step(s_names[idx]);
        end_step();
        if (used_net) {
            last_dispatch = now_us();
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

bool svc_jobs_prepare_sleep(uint32_t timeout_ms)
{
    if (s_lock == NULL) {
        // Zadny worker -> nic ke quiesce (safe). Worker bez zamku (alloc fail)
        // -> nelze bezpecne quiesce -> NEuspavat (busy).
        return (s_worker == NULL);
    }
    jobs_lock();
    s_dispatch_disabled = true;
    jobs_unlock();

    int64_t deadline = now_us() + (int64_t)timeout_ms * 1000;
    while (now_us() < deadline) {
        jobs_lock();
        bool quiet = quiet_locked();   // !step_busy && s_active prazdny
        jobs_unlock();
        if (quiet) {
            return true;   // worker v klidu, dispatch ZUSTAVA zakazany -> volajici uspi
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    // timeout -> volajici zavola resume() (ten dispatch znovu povoli).
    return false;
}

void svc_jobs_resume(void)
{
    if (s_lock == NULL) {
        return;
    }
    jobs_lock();
    s_dispatch_disabled = false;
    jobs_unlock();
    svc_jobs_notify();
}

bool svc_jobs_is_idle(void)
{
    if (s_lock == NULL) {
        return (s_worker == NULL);   // stejna fail-safe logika jako prepare_sleep
    }
    jobs_lock();
    bool r = quiet_locked();
    jobs_unlock();
    return r;
}

bool svc_jobs_is_waiting(void)
{
    return s_waiting;
}

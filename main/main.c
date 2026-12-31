// ai-noter-device - firmware main
//
// Inicializuje HAL vrstvu (displej/LVGL, I2C, tlacitka, IMU, baterie, SD, audio,
// WiFi), spusti status/rec tasky a prepinani typu nahravek (B-double, svc_types).
// Browse UI (menu, seznam, detail) obsluhuje task v mode_tasks.
//
// Ovladani (Phase 0 test):
//   - dlouhy stisk A (PWR)  = start/stop nahravky (zvoleneho typu)
//   - dlouhy stisk B (PLUS) = deep sleep (probuzeni PWR)
//   - dvojklik B            = dalsi typ nahravky
//   - klik A / klik B / dvojklik A = browse (menu, seznam, detail; A-double domu)
//
// Viz roadmap.md a documentation.md.

#include <stdio.h>
#include <string.h>
#include <stdlib.h>         // atof/atoi
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "board_desc.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs.h"

#include "mode_tasks.h"
#include "hal_display.h"
#include "hal_i2c.h"
#include "hal_input.h"
#include "hal_power.h"
#include "hal_storage.h"
#include "i18n.h"
#include "hal_audio.h"
#include "svc_recorder.h"
#include "svc_wifi.h"
#include "svc_lang.h"
#include "devcfg.h"
#include "svc_inkscriptio.h"
#include "svc_jobs.h"
#include "svc_store.h"
#include "svc_types.h"
#include "svc_portal.h"
#include "fs_replace.h"
#include "svc_tasksync.h"
#include "svc_time.h"
#include "svc_screen.h"
#include "auto_sleep.h"
#include "dev_limits.h"
#include "svc_batlog.h"
#include "batt_guard.h"
#include "batt_pct.h"
#include "wav_rescue.h"
#include "mic_level.h"
#include "ui.h"

static const char *TAG = "main";

static TaskHandle_t s_rec_task = NULL;
static volatile bool s_recording = false;
static bool s_audio_ok = false;
static TaskHandle_t s_sleep_task = NULL;
static SemaphoreHandle_t s_rec_lock = NULL;   // serializuje rozhodnuti start-nahravky vs commit-sleepu
static bool s_sleep_committed = false;        // sleep_task se rozhodl uspat -> A-long uz nezacne nahravku
static bool s_rec_busy = false;               // od A-long startu do konce uklidu v rec_task (pod s_rec_lock);
                                              // pokryva i okno, kdy s_recording uz je false, ale rec_task jeste
                                              // nezalozila/nedokoncila soubor
static bool s_restart_pending = false;        // web portal si zarezervoval restart (pod s_rec_lock)
static bool s_media_busy = false;             // the portal reads a WAV (under s_rec_lock)
static int64_t s_media_ban_us = 0;            // when recording, sleep or restart last went first
static uint32_t s_rec_gen = 0;                // generace nahravky; ++ pri kazdem startu (guard proti clobberu, kolo 5)
static rec_type_t s_rec_type;                 // type selected when the recording was started (pod s_rec_lock)

static volatile bool s_card_bad = false;      // SD karta chybi / nejde cist -> nenahravat
static volatile bool s_btn_noise = false;     // stisk tlacitka pri nahravani - nehodnotit jeho zvuk
static volatile bool s_low_batt = false;      // posledni nahravku ukoncila slaba baterie

static int s_limits[LIMIT_COUNT];             // z device.txt pri bootu (viz dev_limits.h)
static volatile uint32_t s_activity_s = 0;    // posledni stisk nebo konec nahravky (s od startu)
static volatile bool s_sleep_auto = false;    // o uspani zada necinnost, ne tlacitko

#define REC_BLOCK_MS  128                // delka bloku ze svc_recorder_write
#define ROOT_NOTICE_S  20         // jak dlouho po startu hlasit stare soubory v koreni karty

static const char *btn_name(hal_btn_t b)
{
    switch (b) {
    case HAL_BTN_A:    return "A(PWR)";
    case HAL_BTN_B:    return "B(PLUS)";
    case HAL_BTN_BOOT: return "BOOT";
    default:           return "?";
    }
}

static const char *evt_name(hal_btn_evt_t e)
{
    switch (e) {
    case HAL_BTN_EVT_CLICK:  return "click";
    case HAL_BTN_EVT_DOUBLE: return "double";
    case HAL_BTN_EVT_LONG:   return "long";
    default:                 return "?";
    }
}

static uint32_t uptime_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}

static void note_activity(void)
{
    s_activity_s = uptime_s();
}

// Ignored while recording, finishing a recording, going to sleep or restarting.
// The check and the change share s_rec_lock with the start of a recording, so a
// recording always gets the type that was on the display.
static void next_type(void)
{
    if (s_rec_lock == NULL || svc_types_cfg()->n < 2) {
        return;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool allowed = !s_recording && !s_rec_busy && !s_sleep_committed && !s_restart_pending;
    bool ok = allowed && svc_types_next();
    xSemaphoreGive(s_rec_lock);
    if (!allowed) {
        return;
    }
    if (!ok) {
        ui_set_activity(_("TYPE ERROR"), UI_ACT_ERROR);   // i18n: max=22
        return;
    }
    const rec_type_t type = svc_types_current();
    // The browse task updates the title and the list (no UI from the callback).
    if (!mode_tasks_type_changed()) {
        ui_set_mode_label(type.name);           // browse is not running
    }
    ESP_LOGI(TAG, "type -> %u (%s)", type.id, type.name);
}

static void on_button(hal_btn_t btn, hal_btn_evt_t evt, void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "button %s: %s", btn_name(btn), evt_name(evt));
    s_btn_noise = true;
    s_sleep_auto = false;
    note_activity();

    // Nez zmizi uvodni logo, kratke stisky nic nedelaji: zapinaci stisk (i
    // opakovany, kdyz je displej jeste tmavy) by jinak otevrel MENU misto
    // domovske obrazovky. Dlouhy stisk = nahravani funguje hned.
    if (evt != HAL_BTN_EVT_LONG && ui_is_starting()) {
        ESP_LOGI(TAG, "kratky stisk pri startu ignorovan");
        return;
    }

    // Zhasnuty displej (nahravani): stisk ho jen rozsviti. Dlouhy stisk A
    // (stop nahravky) plati i potme.
    if (svc_screen_button(btn == HAL_BTN_A && evt == HAL_BTN_EVT_LONG)) {
        return;
    }

    // Dlouhy stisk A = start/stop nahravani (toggle). Rozhodnuti "start vs.
    // usinani" je pod s_rec_lock (Codex kolo 2/3): sleep_task cte s_recording
    // pod stejnym zamkem, takze zadne async okno mezi B-long a A-long.
    if (btn == HAL_BTN_A && evt == HAL_BTN_EVT_LONG && s_rec_task != NULL && s_audio_ok) {
        bool start = false, refused = false;
        if (s_card_bad && !s_recording) {
            ESP_LOGW(TAG, "nahravku nelze zacit - chybi SD karta");
            mode_tasks_post_go_home();      // tam sviti upozorneni
            return;
        }
        if (s_rec_lock != NULL) {
            xSemaphoreTake(s_rec_lock, portMAX_DELAY);
            if (!s_recording) {
                if (!s_sleep_committed && !s_restart_pending) {   // neusina ani nerestartuje
                    s_recording = true;
                    s_rec_busy = true;      // drzi se, dokud rec_task nedokonci uklid
                    s_rec_gen++;            // nova generace (guard proti clobberu ze stare rec_task)
                    s_media_ban_us = esp_timer_get_time();
                    s_rec_type = svc_types_current();
                    start = true;
                } else {
                    refused = true;         // zarizeni usina -> start ignoruj (log az po unlocku)
                }
            } else {
                s_recording = false;        // stop (aktualni generace)
            }
            xSemaphoreGive(s_rec_lock);
        }
        if (start) {
            xTaskNotifyGive(s_rec_task);    // rec_task zacne nahravat
            mode_tasks_post_go_home();      // browse -> HOME (REC indikace na s_main)
        } else if (refused) {
            ESP_LOGW(TAG, "nahravku nelze zacit - zarizeni usina");
        }
        return;
    }
    // Both side buttons (+/KEY and BOOT) do the same, only the direction differs.
    const bool side = (btn == HAL_BTN_B || btn == HAL_BTN_BOOT);
    // Dlouhy stisk krajniho tlacitka = deep sleep. Callback se hned vraci (spec v3 sec.11).
    // ROZHODNUTI (vcetne "nahrava se?") dela sleep_task pod s_rec_lock - tady
    // ZADNE cteni s_recording (bylo by nezamcene), jen notifikace.
    if (side && evt == HAL_BTN_EVT_LONG) {
        if (s_sleep_task != NULL) {
            xTaskNotifyGive(s_sleep_task);
        }
        return;
    }
    // Double click on a side button = next recording type.
    if (side && evt == HAL_BTN_EVT_DOUBLE) {
        next_type();
        return;
    }
    // The remaining clicks and A-double -> browse navigace (jen zaradi do fronty, T5b).
    if (evt == HAL_BTN_EVT_CLICK || (evt == HAL_BTN_EVT_DOUBLE && btn == HAL_BTN_A)) {
        if (!mode_tasks_post(btn, evt)) {
            ESP_LOGW(TAG, "browse: event zahozen (fronta plna / task nebezi)");
        }
    }
}

// Orientace displeje: vychozi levak (tlacitka vlevo, text vzhuru spravne).
// Pravak (orientation=right) je 180 stupnu flip - cislitelny jen kdyz desku
// fyzicky otocis o 180 stupnu (tlacitka na pravou hranu). Prepis pres
// /sdcard/device.txt.
static bool read_orientation_left(void)
{
    bool left = true;   // vychozi levak
    FILE *f = fopen(HAL_STORAGE_MOUNT_POINT "/device.txt", "r");
    if (f != NULL) {
        char line[64];
        while (fgets(line, sizeof(line), f) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "orientation=", 12) == 0) {
                left = (strcmp(line + 12, "left") == 0);
            }
        }
        fclose(f);
    }
    ESP_LOGI(TAG, "orientation: %s-handed", left ? "left" : "right");
    return left;
}

// Zisk mikrofonu z /sdcard/device.txt (mic_gain=NN). Vraci -1 kdyz nenastaveno
// (pak plati vychozi z hal_audio).
static float read_mic_gain(void)
{
    float g = -1.0f;
    FILE *f = fopen(HAL_STORAGE_MOUNT_POINT "/device.txt", "r");
    if (f != NULL) {
        char line[64];
        while (fgets(line, sizeof(line), f) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "mic_gain=", 9) == 0) {
                g = atof(line + 9);
            }
        }
        fclose(f);
    }
    return g;
}

// Should the default type Meeting keep its audio on the server? Follows what
// server.txt says now; when it cannot be read, the audio is not kept.
static bool meeting_keeps_audio(void)
{
    svc_inkscriptio_cfg_t *cfg = calloc(1, sizeof(*cfg));
    esp_err_t r = (cfg != NULL) ? svc_inkscriptio_load_cfg(cfg) : ESP_ERR_NO_MEM;
    bool keep = (r == ESP_OK) ? !cfg->delete_after : svc_wifi_portal_server_missing();
    free(cfg);
    return keep;
}

static void select_language(void)
{
    const size_t cap = 2048 + 1;        // the same limit as in the portal
    char v[DEVCFG_LINE_MAX + 4];
    char *cfg = malloc(cap);
    int n = (cfg != NULL) ? fs_read_all(HAL_STORAGE_MOUNT_POINT "/device.txt", cfg, cap) : -1;
    svc_lang_boot(n > 0 && devcfg_get(cfg, (size_t)n, SVC_LANG_KEY, v, sizeof(v)) ? v : NULL);
    free(cfg);
}

// Casove limity z /sdcard/device.txt; chybejici nebo neplatne = vychozi.
static void read_limits(void)
{
    const size_t cap = 2048 + 1;        // stejny strop jako web portal
    char *cfg = malloc(cap);
    int n = (cfg != NULL) ? fs_read_all(HAL_STORAGE_MOUNT_POINT "/device.txt", cfg, cap) : -1;
    for (int i = 0; i < LIMIT_COUNT; i++) {
        s_limits[i] = dev_limit_get(i, cfg, n > 0 ? (size_t)n : 0);
    }
    char v[DEVCFG_LINE_MAX + 4];
    bool keep_clicks = n > 0 && devcfg_get(cfg, (size_t)n, "click_filter", v, sizeof(v)) && strcmp(v, "off") == 0;
    free(cfg);
    svc_recorder_set_click_filter(!keep_clicks);
    svc_recorder_set_gain(s_limits[LIMIT_REC_GAIN]);
    ESP_LOGI(TAG, "nastaveni: zesileni %d dB, nahravka %d min, displej %d s / %d s, uspani %d min",
             s_limits[LIMIT_REC_GAIN],
             s_limits[LIMIT_REC_MAX], s_limits[LIMIT_REC_SCREEN],
             s_limits[LIMIT_IDLE_SCREEN], s_limits[LIMIT_SLEEP]);
}

static bool rec_is_recording(void)
{
    if (s_rec_lock == NULL) {
        return s_recording;   // fail-safe (bez zamku aspon volatile read)
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool r = s_recording;
    xSemaphoreGive(s_rec_lock);
    return r;
}

// Shodi s_recording na false JEN kdyz od zachyceni `gen` nezacala novejsi
// nahravka (generacni guard - stara rec_task nesmi klobnout novy start; kolo 5).
static void rec_clear_if_gen(uint32_t gen)
{
    if (s_rec_lock == NULL) {
        s_recording = false;
        return;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    if (s_rec_gen == gen) {
        s_recording = false;
    }
    xSemaphoreGive(s_rec_lock);
}

// Nahrava se nebo se nahravka teprve zaklada/uklizi.
static bool rec_is_busy(void)
{
    if (s_rec_lock == NULL) {
        return true;    // bez zamku se neusina
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool r = s_recording || s_rec_busy;
    xSemaphoreGive(s_rec_lock);
    return r;
}

// Snimek pro hlidani baterie: nahrava se a ktera nahravka to je.
static bool rec_snapshot(uint32_t *gen)
{
    if (s_rec_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool r = s_recording;
    *gen = s_rec_gen;
    xSemaphoreGive(s_rec_lock);
    return r;
}

// Sleep se nekonal: indikace + nahravky zase smi (pod s_rec_lock).
static void sleep_abort(bool automatic)
{
    if (!automatic) {
        ui_set_activity(_("DEVICE IS BUSY"), UI_ACT_WAIT);   // i18n: max=22
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    s_sleep_committed = false;
    xSemaphoreGive(s_rec_lock);
}

// Playback and download of recordings (svc_portal_media_gate_t). The decision and
// the busy mark are one step under s_rec_lock, so whoever sets its own flag first
// and then waits for idle can be sure that no WAV is open. Recording does not
// wait: the transfer notices within one block and closes the file.
static bool media_may_run(void)     // under s_rec_lock
{
    return !s_recording && !s_rec_busy && !s_sleep_committed && !s_restart_pending;
}

static bool media_begin(void)
{
    if (s_rec_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool ok = media_may_run() && !s_media_busy;
    if (ok) {
        s_media_busy = true;
    }
    xSemaphoreGive(s_rec_lock);
    return ok;
}

static bool media_allowed(void)
{
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool ok = media_may_run();
    xSemaphoreGive(s_rec_lock);
    return ok;
}

static void media_end(void)
{
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    s_media_busy = false;
    bool banned = !media_may_run();
    int64_t since = s_media_ban_us;
    xSemaphoreGive(s_rec_lock);
    if (banned) {
        ESP_LOGI(TAG, "audio transfer closed %d ms after the request",
                 (int)((esp_timer_get_time() - since) / 1000));
    }
}

static bool media_busy(void)
{
    if (s_rec_lock == NULL) {
        return false;       // media_begin never allows a transfer
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool r = s_media_busy;
    xSemaphoreGive(s_rec_lock);
    return r;
}

// Call after setting s_sleep_committed or s_restart_pending.
static bool media_wait_idle(uint32_t timeout_ms)
{
    int64_t deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    while (media_busy()) {
        if (esp_timer_get_time() >= deadline) {
            ESP_LOGW(TAG, "audio transfer did not end in time");
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

// Brana restartu pro web portal (zmena nastaveni konci restartem). Pod s_rec_lock
// zarezervuje restart (A-long pak nezacne nahravku, B-long neuspi), potom pocka
// na klid workeru vcetne uklidu po prave ukoncene nahravce. false = zaneprazdneno,
// nic se nezmenilo.
static bool restart_gate_acquire(void)
{
    if (s_rec_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    bool ok = !s_recording && !s_rec_busy && !s_sleep_committed && !s_restart_pending;
    if (ok) {
        s_restart_pending = true;
        s_media_ban_us = esp_timer_get_time();
    }
    xSemaphoreGive(s_rec_lock);
    if (!ok) {
        return false;
    }
    if (!media_wait_idle(1500) || !svc_jobs_prepare_sleep(2000)) {
        svc_jobs_resume();
        xSemaphoreTake(s_rec_lock, portMAX_DELAY);
        s_restart_pending = false;
        xSemaphoreGive(s_rec_lock);
        return false;
    }
    return true;
}

static void restart_gate_release(void)
{
    svc_jobs_resume();
    if (s_rec_lock != NULL) {
        xSemaphoreTake(s_rec_lock, portMAX_DELAY);
        s_restart_pending = false;
        xSemaphoreGive(s_rec_lock);
    }
}

static void sleep_task(void *arg)
{
    (void)arg;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // notifikuje B-long nebo necinnost (status_task)
        bool automatic = s_sleep_auto;
        uint32_t activity = s_activity_s;
        if (s_rec_lock == NULL) {
            continue;   // fail-safe: bez zamku nelze bezpecne rozhodnout -> neusinat
        }

        // Atomicky vuci A-long: usnout smime jen kdyz se prave nenahrava.
        xSemaphoreTake(s_rec_lock, portMAX_DELAY);
        bool may_sleep = !s_recording && !s_rec_busy && !s_restart_pending;
        if (may_sleep) {
            s_sleep_committed = true;   // od ted A-long odmitne start nahravky
            s_media_ban_us = esp_timer_get_time();
        }
        xSemaphoreGive(s_rec_lock);
        if (!may_sleep) {
            continue;   // prave se nahrava -> sleep se rusi
        }

        // 1) Browse quiesce (T5b): browse task zahodi rozdelanou praci a potvrdi hold.
        if (!mode_tasks_prepare_sleep(1000)) {
            ESP_LOGW(TAG, "sleep zruseno - browse nepotvrdil");
            mode_tasks_resume();
            sleep_abort(automatic);
            continue;
        }
        // 2) Worker quiesce (dojede bezici upload/poll + uklid po nahravce v s_active).
        // Stisk behem priprav automaticke uspani rusi.
        if (media_wait_idle(1500) && svc_jobs_prepare_sleep(2000) && !(automatic && s_activity_s != activity)) {
            ESP_LOGI(TAG, "uspani: %s", automatic ? "necinnost" : "tlacitko");
            hal_power_deep_sleep();   // nevraci se (cip se restartuje)
        } else {
            ESP_LOGW(TAG, "sleep zruseno - worker busy nebo stisk");
            svc_jobs_resume();
            mode_tasks_resume();      // browse zase smi renderovat (pending dojede)
            sleep_abort(automatic);
        }
    }
}

// Uroven mikrofonu po kazdem zapsanem bloku: varovani a ukazatel na displeji.
static void rec_mic_update(mic_monitor_t *mon, int *log_ms)
{
    int peak, rms;
    svc_recorder_level(&peak, &rms);
    static int s_log_peak = MIC_DB_MIN, s_log_rms = MIC_DB_MIN;   // maxima za 10 s
    s_log_peak = peak > s_log_peak ? peak : s_log_peak;
    s_log_rms = rms > s_log_rms ? rms : s_log_rms;

    if (s_btn_noise) {
        s_btn_noise = false;
        mic_monitor_ignore(mon);
    }
    if (mic_monitor_feed(mon, peak, rms, REC_BLOCK_MS)) {
        ESP_LOGW(TAG, "mic: %d s ticho", MIC_SILENCE_MS / 1000);
        svc_screen_wake();
        mode_tasks_post_go_home();      // varovani je na domovske obrazovce
    }
    mic_rate_t rate = mic_monitor_rate(mon);
    static mic_warn_t s_log_warn = MIC_WARN_NONE;
    static mic_rate_t s_log_rate = MIC_RATE_NONE;
    if (mon->warn != s_log_warn || rate != s_log_rate) {
        ESP_LOGI(TAG, "mic: varovani %d, hodnoceni %d", mon->warn, rate);
        s_log_warn = mon->warn;
        s_log_rate = rate;
    }
    *log_ms += REC_BLOCK_MS;
    if (*log_ms >= 10000) {
        ESP_LOGI(TAG, "mic: max za 10 s spicka %d, uroven %d dBFS", s_log_peak, s_log_rms);
        *log_ms = 0;
        s_log_peak = MIC_DB_MIN;
        s_log_rms = MIC_DB_MIN;
    }
    if (!svc_screen_is_off()) {
        if (mon->warn == MIC_WARN_LOUD) {
            ui_show_mic(peak, mon->hold_db, _("TOO LOUD"), UI_MIC_ERROR);   // i18n: max=22
        } else if (mon->warn == MIC_WARN_SILENCE) {
            ui_show_mic(peak, mon->hold_db, _("NO SOUND?"), UI_MIC_WARN);   // i18n: max=22
        } else if (rate == MIC_RATE_WEAK) {
            ui_show_mic(peak, mon->hold_db, _("WEAK SOUND"), UI_MIC_WARN);   // i18n: max=22
        } else {
            // i18n: max=22
            ui_show_mic(peak, mon->hold_db, rate == MIC_RATE_GOOD ? _("GOOD SOUND") : NULL, UI_MIC_OK);
        }
    }
}

// Konec jedne iterace rec_task: nahravka (vcetne uklidu) je hotova. Kdyz mezitim
// prisel dalsi start (s_recording == true), priznak zustava a uvolni ho az dalsi
// iterace.
static void rec_iteration_done(void)
{
    if (s_rec_lock == NULL) {
        s_rec_busy = false;
        return;
    }
    xSemaphoreTake(s_rec_lock, portMAX_DELAY);
    if (!s_recording) {
        s_rec_busy = false;
    }
    xSemaphoreGive(s_rec_lock);
}

static void rec_task(void *arg)
{
    (void)arg;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // ceka na start (s_recording=true)
        uint32_t my_gen;
        rec_type_t type;
        if (s_rec_lock != NULL) {
            xSemaphoreTake(s_rec_lock, portMAX_DELAY);
            my_gen = s_rec_gen;
            type = s_rec_type;
            xSemaphoreGive(s_rec_lock);
        } else {
            my_gen = s_rec_gen;
            type = s_rec_type;
        }
        // Every type records as rec_NNNN, the type itself goes to the .inf.
        // (task_NNNN exist only from older firmware.)
        static const char prefix[] = "rec_";
        int idx = svc_jobs_next_index(prefix);   // durable NVS commit per nahravku
        if (idx < 1) {                            // -1 = preteceni/nvs chyba, -2 = karta
            ESP_LOGE(TAG, "nelze zalozit nahravku (%s) - index/nvs/karta (%d)", prefix, idx);
            // i18n: max=22
            ui_set_activity(idx == -2 ? _("ERROR") : _("FULL"), UI_ACT_ERROR);
            rec_clear_if_gen(my_gen);
            rec_iteration_done();
            continue;
        }
        char name[24];
        char path[STORE_PATH_MAX];
        snprintf(name, sizeof(name), "%s%04d.wav", prefix, idx);
        // Existujici soubor se nikdy neprepise (cislo je nove, tohle je pojistka).
        bool ok = svc_store_sibling_path(name, STORE_WAV, path, sizeof(path)) &&
                  svc_store_sibling_state(name, STORE_WAV) == STORE_ABSENT &&
                  svc_store_sibling_state(name, STORE_PART) == STORE_ABSENT;
        if (ok) {
            svc_jobs_set_active(path);   // worker tento soubor preskoci (nahrava se)
            ok = svc_jobs_recording_begin(name, &type) && svc_recorder_start(path) == ESP_OK;
        } else {
            ESP_LOGE(TAG, "%s: soubor uz existuje nebo karta nejde cist", name);
        }
        if (!ok) {
            rec_clear_if_gen(my_gen);
            svc_jobs_set_active(NULL);
            ui_show_recording(false, 0);
            ui_set_activity(_("ERROR"), UI_ACT_ERROR);
            rec_iteration_done();
            continue;
        }
        xSemaphoreTake(s_rec_lock, portMAX_DELAY);
        int64_t pressed = s_media_ban_us;
        xSemaphoreGive(s_rec_lock);
        ESP_LOGI(TAG, "recording started %d ms after the press",
                 (int)((esp_timer_get_time() - pressed) / 1000));
        s_low_batt = false;
        ui_show_recording(true, 0);
        svc_screen_rec_start();
        svc_batlog_start(path);
        uint32_t last = 0xFFFFFFFFu;
        mic_monitor_t mic;
        mic_monitor_init(&mic);
        int mic_log_ms = 0;
        while (rec_is_recording()) {
            if (svc_recorder_write() != ESP_OK) {
                ui_set_activity(_("ERROR"), UI_ACT_ERROR);
                break;   // chyba SD/audio -> ukonci nahravku
            }
            rec_mic_update(&mic, &mic_log_ms);
            svc_screen_tick(false);
            uint32_t s = svc_recorder_elapsed_s();
            if (s != last) {
                last = s;
                ui_show_recording(true, s);
            }
            if (s >= (uint32_t)s_limits[LIMIT_REC_MAX] * 60) {
                rec_clear_if_gen(my_gen);   // nejdelsi nahravka (nastavitelne)
            }
        }
        svc_screen_rec_stop();       // rozsvitit i pri konci kvuli chybe nebo stropu delky
        svc_recorder_stop();
        rec_clear_if_gen(my_gen);
        note_activity();
        ui_show_recording(false, 0);
        svc_batlog_stop();           // az po zvuku, ale pred rec_iteration_done (pak uz lze usnout)

        // Nahravka hotova -> predej frontu workeru (upload+prepis bezi na pozadi,
        // takze muzes hned nahravat dal).
        svc_jobs_set_active(NULL);
        rec_iteration_done();
        svc_jobs_notify();
    }
}

static void status_task(void *arg)
{
    (void)arg;
    batt_guard_t guard = { 0 };
    batt_pct_t batt = { 0 };
    auto_sleep_t asleep = { 0 };
    card_watch_t card;
    card_watch_init(&card, hal_storage_sdcard_mounted());
    const char *shown = NULL;       // upozorneni, ktere je prave na displeji
    while (true) {
        float v = hal_power_battery_voltage();
        bool chg = hal_power_is_charging();
        int pct = batt_pct_step(&batt, (int)(v * 1000.0f), chg);

        svc_batlog_sample(v, chg, svc_screen_is_off());

        // Vybita baterie: nahravku radne ukoncit, dokud je na to napeti.
        uint32_t gen = 0;
        bool recording = rec_snapshot(&gen);
        if (batt_guard_sample(&guard, recording, gen, (int)(v * 1000.0f), chg)) {
            ESP_LOGW(TAG, "slaba baterie (%.2f V) - nahravka se ukoncuje", v);
            rec_clear_if_gen(gen);
            mode_tasks_post_go_home();
            s_low_batt = true;
        } else if (chg) {
            s_low_batt = false;
        }

        // SD karta. Pri nahravani se neptame: kdyz karta zmizi, selze zapis a
        // nahravka skonci sama; plany poplach ji nesmi prerusit.
        if (!recording) {
            card_state_t before = card.state;
            // Probing reconfigures the bus, so not while a transfer finishes on it.
            bool probe = card.state != CARD_OK && !media_busy();
            bool returned = card_watch_step(&card, hal_storage_sdcard_sample(probe));
            s_card_bad = (card.state != CARD_OK);
            if (s_card_bad) {
                svc_store_card_lost();
            }
            if (card.state != before) {
                ESP_LOGW(TAG, "SD karta: %s", card.state == CARD_OK ? "OK" :
                         card.state == CARD_MISSING ? "chybi" : "nejde cist");
                if (s_card_bad) {
                    mode_tasks_post_go_home();
                }
            }
            if (returned && restart_gate_acquire()) {
                ESP_LOGW(TAG, "SD karta je zpet - restart");
                ui_set_notice(_("READING CARD"));   // i18n: max=17
                vTaskDelay(pdMS_TO_TICKS(500));
                esp_restart();
            }
        }

        // Soubory ze starsiho firmwaru: zarizeni s nimi nepracuje, uzivatel je
        // presune v pocitaci (tools/sd-presun.sh). Trvale to hlasi web portal.
        bool root_note = svc_store_root_files() > 0 &&
                         esp_timer_get_time() < ROOT_NOTICE_S * 1000000LL;
        const char *notice = card.state == CARD_MISSING ? _("NO CARD") :                  // i18n: max=17
                             card.state == CARD_UNREADABLE ? _("CARD UNREADABLE") :   // i18n: max=17
                             s_low_batt ? _("LOW BATTERY") :           // i18n: max=17
                             root_note ? _("FILES IN ROOT") : NULL;    // i18n: max=17
        if (notice != shown && ui_set_notice(notice)) {
            shown = notice;
            if (notice != NULL) {
                svc_screen_wake();
            }
        }

        char ip[16] = "-";
        svc_wifi_state_t wst = svc_wifi_state();
        bool connected = (wst == SVC_WIFI_CONNECTED);
        bool portal = (wst == SVC_WIFI_PROVISIONING);
        svc_screen_tick(portal || mode_tasks_is_info());

        // Necinnost: uspat (rozhodnuti znovu overi sleep_task pod zamkem).
        uint32_t used = svc_wifi_portal_last_use_s();
        uint32_t act = s_activity_s;
        auto_sleep_in_t in = {
            .now_us = esp_timer_get_time(),
            .activity_us = (used > act ? used : act) * 1000000LL,
            .timeout_us = s_limits[LIMIT_SLEEP] * 60 * 1000000LL,
            .busy = rec_is_busy() || !svc_jobs_is_idle(),
            .waiting = svc_jobs_is_waiting(),
            .charging = chg,
            .low_batt = s_low_batt,
        };
        if (auto_sleep_step(&asleep, &in) && s_sleep_task != NULL) {
            s_sleep_auto = true;
            xTaskNotifyGive(s_sleep_task);
        }
        svc_wifi_get_ip(ip, sizeof(ip));

        hal_imu_data_t imu;
        if (hal_input_imu_read(&imu)) {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | angle x=%.1f y=%.1f z=%.1f",
                     pct, v, chg, svc_wifi_state(), ip, imu.angle_x, imu.angle_y, imu.angle_z);
        } else {
            ESP_LOGI(TAG, "bat %d%% (%.2f V) chg=%d wifi=%d ip=%s | IMU not ready",
                     pct, v, chg, svc_wifi_state(), ip);
        }

        svc_wifi_portal_info_t pi;
        svc_wifi_portal_info(&pi);   // v rezimu nastaveni nese heslo site (heslo zarizeni)
        ui_set_status(connected, portal, ip, SVC_WIFI_AP_SSID, pi.pass, pct, chg);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

// Pamet nastaveni (NVS) nejde pouzit. Bez ni by WiFi driver skoncil abortem
// (restartovaci smycka) a nahravky by nemely cislo. Misto toho ukaz co delat,
// nech cas na pripojeni k USB (cista instalace) a pak usni. PWR = novy pokus.
#define NVS_FAILED_SLEEP_MS  (5 * 60 * 1000)
static void nvs_failed_halt(void)
{
    // The language is one of the settings that cannot be read.
    const char *const text = N_("Settings cannot be read.\n"
                                "Recordings on the card are safe.\n"
                                "Help: inkscriptio.cz/en/go");
    char both[400];
    i18n_select("cs");
    snprintf(both, sizeof(both), "%s\n\n%s", text, i18n_tr(text));
    i18n_select("en");
    ui_show_info(_("Memory error"), both);
    vTaskDelay(pdMS_TO_TICKS(NVS_FAILED_SLEEP_MS));
    hal_power_deep_sleep();   // nevraci se
}

void app_main(void)
{
    ESP_LOGI(TAG, "firmware %s, deska %s", esp_app_get_description()->version,
             go_board_desc.board);

    // Ulozici vrstva (NVS pro konfiguraci)
    bool nvs_ok = (hal_storage_nvs_init() == ESP_OK);
    // Heslo zarizeni (sit nastaveni + portal): hned po NVS a PRED ADC/I2S/WiFi -
    // pri prvnim spusteni si na chvili zapina vnitrni zdroj entropie.
    if (nvs_ok) {
        svc_lang_first_boot();      // before the first write to NVS
        svc_wifi_device_pass_init();
    }

    // Panel bring-up (podsvit az po ui_init, aby nesviti sum z GRAM)
    ESP_ERROR_CHECK(hal_display_init());

    // SD karta (nekriticka) - mountujeme pred ui_init kvuli nacteni orientace
    hal_storage_sdcard_mount();
    // Dokonci/vrat pripadnou rozdelanou vymenu device.txt (web nastaveni) driv,
    // nez ho kdokoli precte (orientace, zisk mikrofonu, heslo portalu).
    if (!fs_replace_recover(HAL_STORAGE_MOUNT_POINT "/device.txt")) {
        // Nedoresena zmena = nevime, jake heslo portalu plati -> STA portal zustane
        // zavreny (jinak by mohl bezet s vychozim heslem).
        ESP_LOGE(TAG, "device.txt: rozdelanou zmenu nejde doresit - web portal zamcen");
        svc_wifi_set_web_locked(true);
    }

    select_language();      // before the first text on the display
    read_limits();

    // Slozky na karte a nejvyssi cisla nahravek.
    int root_files = 0;
    if (hal_storage_sdcard_mounted() && !svc_store_boot(&root_files)) {
        ESP_LOGE(TAG, "slozky na karte nejsou v poradku - nahravani ohlasi chybu");
    }
    if (root_files > 0) {
        ESP_LOGW(TAG, "v koreni karty je %d starsich souboru - presun: tools/sd-presun.sh", root_files);
    }

    // Recording types; needs the highest recording number from svc_store_boot.
    svc_types_boot(meeting_keeps_audio());

    // Nahravky prerusene vypadkem napajeni - pred startem fronty a nahravani.
    char rec_dir[STORE_PATH_MAX];
    snprintf(rec_dir, sizeof(rec_dir), "%s/%s", HAL_STORAGE_MOUNT_POINT, store_dir(STORE_PART));
    int rescued = wav_rescue_dir(rec_dir);
    if (rescued > 0) {
        ESP_LOGW(TAG, "zachraneno nahravek po vypadku: %d", rescued);
    }

    // LVGL UI s orientaci dle /sdcard/device.txt (vychozi levak)
    const bool left_handed = read_orientation_left();
    bool ui_ok = (ui_init(left_handed) == ESP_OK);
    if (!ui_ok) {
        ESP_LOGE(TAG, "ui_init failed");
    }
    ui_set_mode_label(svc_types_current().name);
    svc_screen_init(s_limits[LIMIT_REC_SCREEN], s_limits[LIMIT_IDLE_SCREEN]);   // rozsviti displej
    if (!nvs_ok) {
        nvs_failed_halt();   // nevraci se
    }
    svc_batlog_init();
    // Browse UI (T5b) - po ui_init, pred tlacitky. Selhani = jen bez browse.
    if (ui_ok && mode_tasks_init(left_handed) != ESP_OK) {
        ESP_LOGE(TAG, "mode_tasks_init failed - browse vypnuto");
    }

    // Sdilena I2C sbernice + IMU + audio kodeky (vse na I2C)
    if (hal_i2c_init() == ESP_OK) {
        hal_input_imu_init();
        s_audio_ok = (hal_audio_init() == ESP_OK);
    }
    if (!s_audio_ok) {
        ESP_LOGW(TAG, "audio init failed - nahravani vypnuto");
    } else {
        float g = read_mic_gain();   // volitelne prepsani z device.txt
        if (g >= 0.0f) {
            hal_audio_set_mic_gain_db(g);
            ESP_LOGI(TAG, "mic gain (device.txt): %.1f dB", g);
        }
    }

    // Tlacitka (s_rec_lock musi vzniknout PRED buttons_init, aby A-long/B-long
    // meli zamek k dispozici hned od prvniho stisku).
    s_rec_lock = xSemaphoreCreateMutex();
    if (s_rec_lock == NULL) {
        ESP_LOGE(TAG, "s_rec_lock alloc selhal");   // fail-safe: A-long/sleep gate nize NULL-testuje
    }
    xTaskCreate(sleep_task, "sleep", 4096, NULL, 4, &s_sleep_task);
    hal_input_set_edge_cb(svc_recorder_button_edge);
    hal_input_buttons_init(on_button, NULL);

    // Napajeni / baterie
    hal_power_init();

    // Meeting rezim: nacti server config + spust background worker (fronta na SD).
    svc_jobs_init();
    svc_jobs_start();

    // Tasksync: nacti /sdcard/tasks.txt (nekriticke - chybi/nevalidni jen vypne sync).
    svc_tasksync_init();

    // Tasky pred (potenc. blokujicim) WiFi startem, aby displej i nahravani jely hned.
    // rec_task nedela HTTP (upload dela worker); 6 kB kvuli zapisu .inf (svc_store).
    xTaskCreate(status_task, "status", 6144, NULL, 3, NULL);
    xTaskCreate(rec_task, "rec", 6144, NULL, 4, &s_rec_task);

    ESP_LOGI(TAG, "Phase 0 bring-up done");

    // WiFi: /sdcard/wifi.txt -> NVS -> SoftAP portal
    svc_wifi_set_restart_gate(restart_gate_acquire, restart_gate_release);
    static const svc_portal_media_gate_t media_gate = {
        .begin = media_begin, .allowed = media_allowed, .end = media_end,
    };
    svc_portal_set_media_gate(&media_gate);
    svc_portal_init();
    if (svc_wifi_init() == ESP_OK) {
        svc_wifi_start();
        svc_time_init();   // SNTP - synchronizuje cas pro started_at v upload meta
    } else {
        ESP_LOGE(TAG, "svc_wifi_init failed - WiFi vypnuto");
    }
}

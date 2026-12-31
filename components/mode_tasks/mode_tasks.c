// mode_tasks - browse navigace (viz mode_tasks.h). Model (spec Lifecycle):
//  - button callback: queue klik + notify bit NB_EVT; GO_HOME / SET_MODE jen
//    latched notify bity (neztrati se ani pri plne fronte)
//  - sleep-hold vlastni jen sleep_task (prepare/resume); task po kazdem
//    probuzeni pri parkovani ACKne aktualni generaci (browse_hold)
//  - kazda akce: kandidat -> render -> commit do s_nav az po uspechu; neuspech
//    nebo preempce -> s_pending (retry 500 ms); invariant s_nav == displej
//  - kliky jsou FIFO prace (nepreemptuji), preemptuji jen hold/GO_HOME/SET_MODE
#include "mode_tasks.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "svc_jobs.h"
#include "svc_wifi.h"
#include "ui.h"
#include "i18n.h"
#include "browse_util.h"
#include "browse_nav.h"
#include "browse_hold.h"
#include "svc_types.h"

static const char *TAG = "mode_tasks";

#define NB_EVT       (1u << 0)
#define NB_GO_HOME   (1u << 1)
#define NB_SET_MODE  (1u << 2)
#define NB_SLEEP     (1u << 3)
#define NB_RESUME    (1u << 4)
#define NB_PREEMPT   (NB_GO_HOME | NB_SET_MODE | NB_SLEEP)

#define BROWSE_LIST_CAP      64
#define PAGE_BYTES           2048
#define CHUNK                512
#define TXT_MISSING_RETRIES  3
#define TXT_MISSING_DELAY_MS 100
#define RENDER_TRIES         3
#define RENDER_RETRY_MS      100
#define PENDING_RETRY_MS     500
#define ACK_POLL_MS          50
#define QUEUE_DEPTH          8
#define TASK_STACK           6144
#define TASK_PRIO            3

typedef struct {
    hal_btn_t     btn;
    hal_btn_evt_t evt;
} btn_msg_t;

typedef struct {
    char            name[64];     // "rec_0051.wav"
    char            title[24];    // "rec_0051"
    ui_item_state_t state;
    size_t          offset;       // zacatek zobrazene stranky v .txt
    int             page_len;     // delka zobrazene stranky (dalsi from = offset + page_len)
    bool            at_end;       // zobrazena stranka konci na EOF
} detail_state_t;

typedef enum { EX_OK = 0, EX_FAIL, EX_STOP } ex_res_t;

// Sdilene (chranene / atomicke)
static TaskHandle_t        s_task;
static QueueHandle_t       s_q;
static SemaphoreHandle_t   s_browse_lock;   // chrani s_hold
static SemaphoreHandle_t   s_ack_sem;       // binarni, browse -> sleep_task
static browse_hold_t       s_hold;
static volatile bool       s_browsing;
static volatile bool       s_info;
static bool                s_left_handed = true;   // set before the task starts

// Jen mode_tasks task
static rec_type_t      s_type;             // whose recordings the list shows
static nav_state_t     s_nav;              // commitnuty = na displeji
static struct {
    bool         valid;
    nav_state_t  cand;
    nav_action_t act;
} s_pending;
static detail_state_t  s_det;
static svc_jobs_item_t s_items[BROWSE_LIST_CAP];   // BSS, ne stack (kolo 3)
static int             s_item_count;
static ui_row_t        s_rows[UI_LIST_ROWS];
static char            s_page[PAGE_BYTES];
static const char *const MENU_ITEMS[NAV_MENU_ITEMS] = {
    N_("Recordings"), N_("Portal"), N_("Info"), N_("Back"),   // i18n: max=20
};
#define INFO_REFRESH_MS 2000          // obrazovka Portal sleduje zmenu site
static char s_info_shown[400];        // naposledy vykresleny text obrazovky Portal

// ---------------- lifecycle helpery ----------------

static bool hold_active(void)
{
    xSemaphoreTake(s_browse_lock, portMAX_DELAY);
    bool h = s_hold.hold;
    xSemaphoreGive(s_browse_lock);
    return h;
}

// Prerusit rozdelanou akci? Jen silnejsi zamery (hold/GO_HOME/SET_MODE), NE kliky.
// ulTaskNotifyValueClear(NULL, 0) = cteni bez mazani, stav notifikace nemeni.
static bool should_stop(void)
{
    return (ulTaskNotifyValueClear(NULL, 0) & NB_PREEMPT) != 0 || hold_active();
}

// Parkovani pri sleep-holdu. Po KAZDEM probuzeni recheck + ACK nove generace.
// Vraci true = task parkoval (hold uz skoncil). Bity prijate behem parkovani
// (krome RESUME/SLEEP) se predaji pres *carry (xTaskNotifyWait maze stav).
static bool park_if_held(uint32_t *carry)
{
    bool parked = false;
    for (;;) {
        bool need_ack = false;
        xSemaphoreTake(s_browse_lock, portMAX_DELAY);
        bool held = browse_hold_poll(&s_hold, &need_ack);
        xSemaphoreGive(s_browse_lock);
        if (!held) {
            return parked;
        }
        if (need_ack) {
            xSemaphoreGive(s_ack_sem);
        }
        parked = true;
        uint32_t b = 0;
        xTaskNotifyWait(0, UINT32_MAX, &b, portMAX_DELAY);
        *carry |= b & ~(NB_RESUME | NB_SLEEP);
    }
}

// Kandidatni render s retry. EX_STOP = mezitim prisel silnejsi zamer.
#define RENDER_TRY(expr) do {                                   \
        int _t;                                                  \
        for (_t = 0; _t < RENDER_TRIES; _t++) {                  \
            if (should_stop()) {                                 \
                return EX_STOP;                                  \
            }                                                    \
            if (expr) {                                          \
                break;                                           \
            }                                                    \
            vTaskDelay(pdMS_TO_TICKS(RENDER_RETRY_MS));          \
        }                                                        \
        if (_t == RENDER_TRIES) {                                \
            return EX_FAIL;                                      \
        }                                                        \
    } while (0)

// ---------------- akce ----------------

static ui_item_state_t map_state(job_ui_state_t s)
{
    switch (s) {
    case JOB_UI_DONE:  return UI_ITEM_DONE;
    case JOB_UI_ERROR: return UI_ITEM_ERROR;
    case JOB_UI_ON_WEB: return UI_ITEM_ON_WEB;
    case JOB_UI_NO_TXT: return UI_ITEM_NO_TXT;
    default:           return UI_ITEM_PENDING;
    }
}

// "rec_0051.wav" -> "rec_0051" (orez na cap, nikdy preteceni)
static void strip_wav(const char *name, char *out, size_t cap)
{
    strlcpy(out, name, cap);
    char *dot = strrchr(out, '.');
    if (dot != NULL) {
        *dot = '\0';
    }
}

static ex_res_t act_list(nav_state_t *c, bool reload)
{
    if (reload) {
        if (should_stop()) {
            return EX_STOP;
        }
        int64_t t0 = esp_timer_get_time();
        int n = svc_jobs_list(s_type.id, s_items, BROWSE_LIST_CAP, should_stop);   // MIMO lock
        s_item_count = (n > 0) ? n : 0;
        if (n < 0) {
            return EX_STOP;
        }
        ESP_LOGI(TAG, "list %s: %d polozek za %lld ms, stack hwm %u B", s_type.name,
                 s_item_count, (long long)((esp_timer_get_time() - t0) / 1000),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        if (should_stop()) {
            return EX_STOP;
        }
    }
    c->list_total = s_item_count;
    if (c->list_sel >= s_item_count) {
        c->list_sel = s_item_count > 0 ? s_item_count - 1 : 0;
    }
    c->list_first = browse_list_first(s_item_count, c->list_sel, UI_LIST_ROWS, c->list_first);
    int cnt = s_item_count - c->list_first;
    if (cnt > UI_LIST_ROWS) {
        cnt = UI_LIST_ROWS;
    }
    if (cnt < 0) {
        cnt = 0;
    }
    for (int i = 0; i < cnt; i++) {
        const svc_jobs_item_t *it = &s_items[c->list_first + i];
        strip_wav(it->name, s_rows[i].name, sizeof(s_rows[i].name));
        s_rows[i].state = map_state(it->state);
        browse_fmt_date(it->date, s_rows[i].date, sizeof(s_rows[i].date));
    }
    RENDER_TRY(ui_show_browse_list(s_rows, cnt, c->list_sel - c->list_first, s_item_count,
                                   c->list_first, s_type.name));
    return EX_OK;
}

// Sestav+zobraz stranku od `from` do kandidata d (commit do s_det dela volajici).
// until > 0: going back - the page ends exactly at `until` and is shown from its bottom.
static ex_res_t load_page(detail_state_t *d, size_t from, size_t until)
{
    int  want = (until > from) ? (int)(until - from) : (int)sizeof(s_page) - 1;
    int  skip = 0;
    int  fill = 0;
    int  retries = 0;
    bool eof = false;
    while (fill < want) {
        if (should_stop()) {
            return EX_STOP;
        }
        // read_txt_chunk cte max cap-1 B (cap vcetne NUL); cap >= 2 vzdy
        size_t cap = (size_t)(want - fill) + 1;
        if (cap > CHUNK + 1) {
            cap = CHUNK + 1;
        }
        int n = svc_jobs_read_txt_chunk(d->name, from + (size_t)fill, s_page + fill, cap);
        if (should_stop()) {
            return EX_STOP;
        }
        if (n < 0) {
            RENDER_TRY(ui_browse_detail_show_msg(d->title, d->state, _("[read error]")));
            d->offset = from;   // up then goes back to the page before
            d->page_len = 0;
            d->at_end = true;
            return EX_OK;
        }
        if (n == 0 && from == 0 && fill == 0) {
            // 0 = chybejici i prazdny .txt; chvili pockej (publish okno unlink+rename)
            if (++retries > TXT_MISSING_RETRIES) {
                RENDER_TRY(ui_browse_detail_show_msg(d->title, d->state, _("[empty transcript]")));
                d->offset = 0;
                d->page_len = 0;
                d->at_end = true;
                return EX_OK;
            }
            vTaskDelay(pdMS_TO_TICKS(TXT_MISSING_DELAY_MS));
            continue;
        }
        fill += n;
        if ((size_t)n < cap - 1) {
            eof = true;   // kratke cteni bez chyby = konec souboru
            break;
        }
    }
    if (fill == 0 && from > 0) {
        // soubor presne na hranici stranky: zadna prazdna stranka, jen [konec]
        RENDER_TRY(ui_browse_detail_show_end());
        d->at_end = true;
        return EX_OK;
    }
    if (!eof) {
        int t = browse_utf8_trim(s_page, fill);
        if (t > 0) {
            fill = t;   // pojistka: 0 by znamenal zadny progres
        }
    }
    s_page[fill] = '\0';
    if (until > 0 && from > 0) {
        skip = browse_utf8_skip(s_page, fill);   // starts at an arbitrary byte
    }
    bool busy = !svc_jobs_is_idle();
    RENDER_TRY(ui_browse_detail_show_page(d->title, d->state, busy, s_page + skip, until > 0));
    d->offset = from + (size_t)skip;
    d->page_len = fill - skip;
    d->at_end = eof;
    return EX_OK;
}

static ex_res_t act_open_detail(nav_state_t *c)
{
    if (c->list_sel < 0 || c->list_sel >= s_item_count) {
        c->screen = NAV_LIST;   // seznam se mezitim zmenil -> jen obnov seznam
        return act_list(c, true);
    }
    const svc_jobs_item_t *it = &s_items[c->list_sel];
    detail_state_t d;
    memset(&d, 0, sizeof(d));
    strlcpy(d.name, it->name, sizeof(d.name));
    strip_wav(it->name, d.title, sizeof(d.title));
    d.state = map_state(it->state);
    ex_res_t r;
    if (d.state == UI_ITEM_DONE) {
        r = load_page(&d, 0, 0);
    } else {
        // .txt neni -> nestreamovat, jen stavova hlaska
        const char *msg = (d.state == UI_ITEM_ERROR)  ? _("Transcription failed")
                        : (d.state == UI_ITEM_ON_WEB) ? _("The transcript is on the web")
                        : (d.state == UI_ITEM_NO_TXT) ? _("No transcript")
                                                      : _("Waiting for transcription");
        d.at_end = true;
        r = EX_OK;
        RENDER_TRY(ui_browse_detail_show_msg(d.title, d.state, msg));
    }
    if (r == EX_OK) {
        s_det = d;
        ESP_LOGI(TAG, "detail %s, stack hwm %u B", d.name,
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
    return r;
}

static ex_res_t act_detail_down(void)
{
    if (should_stop()) {
        return EX_STOP;
    }
    ui_scroll_res_t sr = ui_browse_detail_scroll_down();
    if (sr == UI_SCROLL_MOVED) {
        return EX_OK;
    }
    if (sr == UI_SCROLL_LOCK_FAIL) {
        return EX_FAIL;
    }
    if (s_det.at_end) {
        RENDER_TRY(ui_browse_detail_show_end());
        return EX_OK;
    }
    detail_state_t d = s_det;
    ex_res_t r = load_page(&d, s_det.offset + (size_t)s_det.page_len, 0);
    if (r == EX_OK) {
        s_det = d;
    }
    return r;
}

static ex_res_t act_detail_up(void)
{
    if (should_stop()) {
        return EX_STOP;
    }
    ui_scroll_res_t sr = ui_browse_detail_scroll_up();
    if (sr == UI_SCROLL_MOVED) {
        return EX_OK;
    }
    if (sr == UI_SCROLL_LOCK_FAIL) {
        return EX_FAIL;
    }
    if (s_det.offset == 0) {
        return EX_OK;   // start of the transcript
    }
    const size_t max = sizeof(s_page) - 1;
    detail_state_t d = s_det;
    ex_res_t r = load_page(&d, s_det.offset > max ? s_det.offset - max : 0, s_det.offset);
    if (r == EX_OK) {
        s_det = d;
    }
    return r;
}

// Obsah obrazovky Portal ze stavu sluzby: text (adresa + prihlaseni, nebo proc
// portal neni dostupny) a QR kody na dalsich strankach (qr_n = kolik jich je).
// Vlastni heslo se na displeji neukazuje.
#define INFO_QR_MAX (NAV_INFO_PAGES - 1)
typedef struct {
    const char *title;
    char text[400];
    int  qr_n;
    char qr[INFO_QR_MAX][96];
    const char *qr_title[INFO_QR_MAX];
} info_view_t;

static void info_build_portal(info_view_t *v)
{
    svc_wifi_portal_info_t pi;
    svc_wifi_portal_info(&pi);
    v->title = _("Portal");
    v->qr_n = 0;
    switch (pi.mode) {
    case SVC_WIFI_PORTAL_SETUP:
        snprintf(v->text, sizeof(v->text),
                 _("Wi-Fi setup mode\n\nNetwork: %s\nPassword: %s\n\nThen open\nhttp://%s\n\nBottom button: QR codes"),
                 SVC_WIFI_AP_SSID, pi.pass, pi.ip);
        // 1) pripojeni k siti: standardni zapis pro fotoaparat telefonu. Nazev
        //    site ani heslo zarizeni neobsahuji znaky k escapovani ( \ ; , : " ).
        // 2) adresa stranky nastaveni - telefon ji po pripojeni pres QR sam
        //    neotevre (captive portal se z fotoaparatu nespusti).
        if (pi.pass[0] != '\0') {
            snprintf(v->qr[0], sizeof(v->qr[0]), "WIFI:T:WPA;S:%s;P:%s;;", SVC_WIFI_AP_SSID, pi.pass);
            v->qr_title[0] = _("1. Join the network");   // i18n: max=22
            snprintf(v->qr[1], sizeof(v->qr[1]), "http://%s/", pi.ip);
            v->qr_title[1] = _("2. Open the settings");   // i18n: max=22
            v->qr_n = 2;
        }
        break;
    case SVC_WIFI_PORTAL_RUNNING:
        if (pi.custom) {
            snprintf(v->text, sizeof(v->text),
                     _("http://%s\n\nName: admin\nPassword: your own\n(set in the portal\nor in device.txt)\n\nBottom button: QR code"), pi.ip);
        } else {
            snprintf(v->text, sizeof(v->text),
                     _("http://%s\n\nName: admin\nPassword: %s\n\nBottom button: QR code"), pi.ip, pi.pass);
        }
        // Jen adresa: heslo v odkazu by zustalo v historii prohlizece.
        snprintf(v->qr[0], sizeof(v->qr[0]), "http://%s/", pi.ip);
        v->qr_title[0] = _("Open the portal");   // i18n: max=22
        v->qr_n = 1;
        break;
    case SVC_WIFI_PORTAL_OFF:
        strlcpy(v->text, _("The portal is off\n(device.txt: web_portal=off)"), sizeof(v->text));
        break;
    case SVC_WIFI_PORTAL_ERROR:
        strlcpy(v->text, _("The portal did not\nstart. Try to restart\nthe device."), sizeof(v->text));
        break;
    case SVC_WIFI_PORTAL_LOCKED:
        strlcpy(v->text, _("The portal is locked:\nsettings on the card\ncould not be read."), sizeof(v->text));
        break;
    default:
        strlcpy(v->text, _("No network.\nThe portal starts\nafter Wi-Fi connects."), sizeof(v->text));
        break;
    }
}

// Obsah obrazovky INFO podle polozky menu, ze ktere se prislo.
static void info_build(info_view_t *v, int menu_sel)
{
    if (menu_sel != NAV_MENU_INFO) {
        info_build_portal(v);
        return;
    }
    v->title = _("Info");
    v->qr_n = 0;
    // Verejne repo InkScriptio - tam se hlasi i potize s timto zarizenim.
    snprintf(v->text, sizeof(v->text),
             _("InkScriptio Go\nVersion: %s\n\ngithub.com/\nmichaelkalus/InkScriptio"),
             esp_app_get_description()->version);
}

// What the display should show, to notice a change: title and data of the QR code, or the text.
static void info_key(const info_view_t *v, int page, char *key, size_t cap)
{
    if (page >= 1) {
        snprintf(key, cap, "QR%d:%s:%s", page, v->qr_title[page - 1], v->qr[page - 1]);
    } else {
        snprintf(key, cap, "%s:%s", v->title, v->text);
    }
}

// Jeden pokus o vykresleni stranky (page uz po browse_info_page). Kdyz kod nejde
// zobrazit (pamet LVGL), ukaze text. false = jen timeout zamku.
static bool info_render(const info_view_t *v, int page)
{
    if (page >= 1) {
        ui_qr_res_t r = ui_show_qr(v->qr_title[page - 1], v->qr[page - 1]);
        if (r == UI_QR_OK) {
            return true;
        }
        if (r == UI_QR_LOCK_FAIL) {
            return false;
        }
    }
    return ui_show_info(v->title, v->text);
}

static ex_res_t act_show_info(nav_state_t *c)
{
    static info_view_t v;   // jen browse task; mimo stack
    info_build(&v, c->menu_sel);
    int page = browse_info_page(c->info_page, v.qr_n);
    RENDER_TRY(info_render(&v, page));
    c->info_page = page;    // kandidat se commitne s opravdu zobrazenou strankou
    info_key(&v, page, s_info_shown, sizeof(s_info_shown));
    return EX_OK;
}

static bool show_menu(int selected)
{
    const char *items[NAV_MENU_ITEMS];
    for (int i = 0; i < NAV_MENU_ITEMS; i++) {
        items[i] = i18n_tr(MENU_ITEMS[i]);
    }
    return ui_show_menu(items, NAV_MENU_ITEMS, selected);
}

static ex_res_t execute(nav_state_t *c, nav_action_t act)
{
    switch (act) {
    case NAV_ACT_NONE:
    case NAV_ACT_LABEL_ONLY:
        return EX_OK;
    case NAV_ACT_SHOW_HOME:
        RENDER_TRY(ui_home_show());
        return EX_OK;
    case NAV_ACT_SHOW_MENU:
        RENDER_TRY(show_menu(c->menu_sel));
        return EX_OK;
    case NAV_ACT_LOAD_LIST:
        return act_list(c, true);
    case NAV_ACT_SHOW_LIST:
        return act_list(c, false);
    case NAV_ACT_OPEN_DETAIL:
        return act_open_detail(c);
    case NAV_ACT_DETAIL_DOWN:
        return act_detail_down();
    case NAV_ACT_DETAIL_UP:
        return act_detail_up();
    case NAV_ACT_SHOW_INFO:
        return act_show_info(c);
    }
    return EX_OK;
}

// Vykonej kandidata; uspech -> commit, jinak -> s_pending (retry pozdeji).
static void commit_or_pend(nav_state_t cand, nav_action_t act)
{
    ex_res_t r = execute(&cand, act);
    if (r == EX_OK) {
        s_nav = cand;
        s_browsing = (s_nav.screen != NAV_HOME);
        s_info = (s_nav.screen == NAV_INFO);
        s_pending.valid = false;
    } else {
        s_pending.valid = true;
        s_pending.cand = cand;
        s_pending.act = act;
    }
}

// Novy zamer nad `base`. NONE/LABEL_ONLY navigaci ani pending nemeni.
static void run(const nav_state_t *base, nav_input_t in)
{
    nav_state_t cand;
    nav_action_t act = browse_nav_step(base, in, UI_LIST_ROWS, &cand);
    if (act == NAV_ACT_NONE || act == NAV_ACT_LABEL_ONLY) {
        return;
    }
    s_pending.valid = false;   // novy zamer nahrazuje pending (GO_HOME, SET_MODE matice)
    commit_or_pend(cand, act);
}

static bool map_btn(const btn_msg_t *m, nav_input_t *in)
{
    if (m->evt == HAL_BTN_EVT_CLICK && m->btn == HAL_BTN_A) {
        *in = NAV_IN_A_CLICK;
        return true;
    }
    if (m->evt == HAL_BTN_EVT_CLICK && (m->btn == HAL_BTN_B || m->btn == HAL_BTN_BOOT)) {
        *in = browse_side_input(m->btn == HAL_BTN_B, s_left_handed);
        return true;
    }
    if (m->evt == HAL_BTN_EVT_DOUBLE && m->btn == HAL_BTN_A) {
        *in = NAV_IN_A_DOUBLE;
        return true;
    }
    return false;
}

static void task_main(void *arg)
{
    (void)arg;
    uint32_t carry = 0;
    bool no_wait = false;
    for (;;) {
        uint32_t bits = carry;
        carry = 0;
        if (bits == 0 && !no_wait) {
            xTaskNotifyWait(0, UINT32_MAX, &bits,
                            s_pending.valid ? pdMS_TO_TICKS(PENDING_RETRY_MS)
                            : (s_nav.screen == NAV_INFO ? pdMS_TO_TICKS(INFO_REFRESH_MS)
                                                        : portMAX_DELAY));
        }
        no_wait = false;

        // 1) sleep-hold: ACK + parkovani (na zacatku smycky se nic nedrzi)
        if (park_if_held(&carry)) {
            carry |= bits & ~(NB_RESUME | NB_SLEEP);   // bity teto iterace neztratit
            no_wait = true;
            continue;
        }
        // 2) GO_HOME (zahodi pending)
        if (bits & NB_GO_HOME) {
            // klik(y) zafrontovane PRED A-long jsou zastarale - jinak by po navratu
            // domu otevrely menu nad REC obrazovkou
            xQueueReset(s_q);
            nav_state_t base = s_pending.valid ? s_pending.cand : s_nav;
            run(&base, NAV_IN_GO_HOME);
        }
        // 3) SET_MODE (titulek vzdy, seznam dle matice)
        if (bits & NB_SET_MODE) {
            s_type = svc_types_current();
            xQueueReset(s_q);   // kliky pred B-double jsou zastarale (stary rezim)
            for (int t = 0; t < RENDER_TRIES; t++) {
                if (ui_set_mode_label(s_type.name)) {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(RENDER_RETRY_MS));
            }
            nav_state_t base = s_pending.valid ? s_pending.cand : s_nav;
            run(&base, NAV_IN_SET_MODE);
        }
        // 4) retry pending
        if (s_pending.valid) {
            commit_or_pend(s_pending.cand, s_pending.act);
        }
        // 5) kliky FIFO - jen kdyz neni pending a nic silnejsiho neceka
        btn_msg_t m;
        while (!s_pending.valid && !should_stop() && xQueueReceive(s_q, &m, 0) == pdTRUE) {
            nav_input_t in;
            if (map_btn(&m, &in)) {
                run(&s_nav, in);
            }
        }
        // 6) obrazovka Portal (Info se nemeni): prekresli, kdyz se mezitim zmenil stav site
        //    (pripojeni, IP, rezim nastaveni). Neuspech = zkusi se pri dalsim tiku.
        if (s_nav.screen == NAV_INFO && !s_pending.valid && !should_stop()) {
            static info_view_t v;
            static char key[sizeof(s_info_shown)];
            info_build(&v, s_nav.menu_sel);
            // stav se mohl zmenit tak, ze zobrazena stranka s QR uz neexistuje
            int page = browse_info_page(s_nav.info_page, v.qr_n);
            info_key(&v, page, key, sizeof(key));
            if (strcmp(key, s_info_shown) != 0 && info_render(&v, page)) {
                s_nav.info_page = page;
                strlcpy(s_info_shown, key, sizeof(s_info_shown));
            }
        }
    }
}

// ---------------- verejne API ----------------

esp_err_t mode_tasks_init(bool left_handed)
{
    s_left_handed = left_handed;
    s_type = svc_types_current();
    memset(&s_nav, 0, sizeof(s_nav));   // NAV_HOME
    s_q = xQueueCreate(QUEUE_DEPTH, sizeof(btn_msg_t));
    s_browse_lock = xSemaphoreCreateMutex();
    s_ack_sem = xSemaphoreCreateBinary();
    if (s_q == NULL || s_browse_lock == NULL || s_ack_sem == NULL) {
        ESP_LOGE(TAG, "alloc selhal - browse UI vypnuto");
        return ESP_ERR_NO_MEM;   // s_task zustava NULL -> API jsou no-op
    }
    if (xTaskCreate(task_main, "browse", TASK_STACK, NULL, TASK_PRIO, &s_task) != pdPASS) {
        s_task = NULL;
        ESP_LOGE(TAG, "xTaskCreate selhal - browse UI vypnuto");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "browse UI init OK");
    return ESP_OK;
}

bool mode_tasks_post(hal_btn_t btn, hal_btn_evt_t evt)
{
    if (s_task == NULL) {
        return false;
    }
    btn_msg_t m = { .btn = btn, .evt = evt };
    if (xQueueSend(s_q, &m, 0) != pdTRUE) {
        return false;
    }
    xTaskNotify(s_task, NB_EVT, eSetBits);
    return true;
}

bool mode_tasks_type_changed(void)
{
    if (s_task == NULL) {
        return false;
    }
    xTaskNotify(s_task, NB_SET_MODE, eSetBits);
    return true;
}

void mode_tasks_post_go_home(void)
{
    if (s_task != NULL) {
        xTaskNotify(s_task, NB_GO_HOME, eSetBits);
    }
}

bool mode_tasks_prepare_sleep(uint32_t timeout_ms)
{
    if (s_task == NULL) {
        return true;   // browse nebezi -> neni co quiesce
    }
    xSemaphoreTake(s_browse_lock, portMAX_DELAY);
    uint32_t my_gen = browse_hold_begin(&s_hold);
    xSemaphoreTake(s_ack_sem, 0);             // vycisti stary ACK
    xSemaphoreGive(s_browse_lock);
    xTaskNotify(s_task, NB_SLEEP, eSetBits);  // latched
    // Zadna fast-path "HOME -> hned true": task muze byt v prechodu HOME->MENU.
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    while ((TickType_t)(xTaskGetTickCount() - start) < limit) {
        if (xSemaphoreTake(s_ack_sem, pdMS_TO_TICKS(ACK_POLL_MS)) == pdTRUE) {
            xSemaphoreTake(s_browse_lock, portMAX_DELAY);
            bool ok = browse_hold_acked(&s_hold, my_gen);
            xSemaphoreGive(s_browse_lock);
            if (ok) {
                return true;
            }
        }
    }
    return false;
}

void mode_tasks_resume(void)
{
    if (s_task == NULL) {
        return;
    }
    xSemaphoreTake(s_browse_lock, portMAX_DELAY);
    browse_hold_end(&s_hold);
    xSemaphoreGive(s_browse_lock);
    xTaskNotify(s_task, NB_RESUME, eSetBits);
}

bool mode_tasks_is_browsing(void)
{
    return s_browsing;
}

bool mode_tasks_is_info(void)
{
    return s_info;
}

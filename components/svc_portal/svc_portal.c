#include "svc_portal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio_srv.h"
#include "formenc.h"
#include "portal_html.h"
#include "portal_page.h"
#include "rec_catalog.h"
#include "rec_text.h"
#include "svc_jobs.h"
#include "svc_store.h"
#include "svc_types.h"
#include "svc_wifi.h"

static const char *TAG = "svc_portal";

#define SEARCH_MS     3000          // pak stranka nabidne pokracovani
#define TXT_PART      (64 * 1024)   // prepis na jednu stranku detailu
#define IO_BUF        4096
#define TITLE_READ    256
#define FORM_MAX      256
#define FORM_MS       5000
#define QUERY_STR_MAX 512           // CONFIG_HTTPD_MAX_URI_LEN

// Vsechny handlery bezi v jedinem tasku httpd -> staticky stav nepotrebuje zamek.
static rec_cat_t s_cat;
static uint32_t  s_cat_gen;
static bool      s_cat_ok;

// ---------------- Spolecne ----------------

static void wav_name(const rec_item_t *it, char out[16])
{
    snprintf(out, 16, "%s_%04u.wav", it->kind == STORE_KIND_TASK ? "task" : "rec",
             (unsigned)(it->index % 10000));
}

// "rec_0052" (bez pripony) -> "rec_0052.wav". Vystup se sklada znovu z cisla,
// takze je bezpecny do odkazu i hlavicky.
static bool wav_from_base(const char *base, char out[16])
{
    char f[24];
    store_id_t id;
    store_ext_t ext;
    int n = snprintf(f, sizeof(f), "%s.wav", base);
    if (n <= 0 || n >= (int)sizeof(f) || !store_name_parse(f, &id, &ext) || ext != STORE_WAV) {
        return false;
    }
    const rec_item_t it = { .kind = (uint8_t)id.kind, .index = (uint16_t)id.index };
    wav_name(&it, out);
    return true;
}

static int base_len(const char *wav)
{
    return (int)strcspn(wav, ".");
}

// Cas nahravky bez zvuku: ulozeny pri mazani zvuku, jinak cas prepisu.
static time_t saved_date(const char *wav, time_t fallback)
{
    char v[24];
    if (svc_store_inf_get(wav, "date", v, sizeof(v)) == STORE_INF_OK && v[0] != '\0') {
        long long t = strtoll(v, NULL, 10);
        if (t > 0) {
            return (time_t)t;
        }
    }
    return fallback;
}

// Nadpis: zacatek prepisu, jinak "(prazdny prepis)" nebo typ a datum.
static void make_title(const char *wav, bool has_txt, const char *date, char *out, size_t cap)
{
    char *head = has_txt ? malloc(TITLE_READ + 1) : NULL;
    if (head != NULL) {
        int n = svc_jobs_read_txt_chunk(wav, 0, head, TITLE_READ + 1);
        size_t l = (n > 0) ? rec_title(head, (size_t)n, out, cap) : 0;
        free(head);
        if (l > 0) {
            return;
        }
        if (n >= 0) {
            strlcpy(out, "(prazdny prepis)", cap);
            return;
        }
    }
    char label[TYPE_NAME_MAX + 1];
    svc_types_label(wav, label, sizeof(label));
    snprintf(out, cap, "%s %s", label, date[0] != '\0' ? date : wav);
}

static const char *state_badge(job_ui_state_t st)
{
    switch (st) {
    case JOB_UI_DONE:   return "";
    case JOB_UI_ON_WEB: return "<span class='b ok'>Prepis je na webu</span>";
    case JOB_UI_NO_TXT: return "<span class='b mut'>Bez prepisu</span>";
    case JOB_UI_ERROR:  return "<span class='b bad'>Prepis selhal</span>";
    default:            return "<span class='b wait'>Ceka na prepis</span>";
    }
}

static esp_err_t error_page(httpd_req_t *req, const char *status, const char *text)
{
    page_t p;
    httpd_resp_set_status(req, status);
    page_begin_nav(&p, req, "Nahravky", PAGE_RECORDINGS);
    page_send(&p, "<div class=card>");
    page_send(&p, text);        // konstanta z kodu
    page_send(&p, "</div><p><a href=/recordings>&larr; Nahravky</a></p>");
    return page_end(&p);
}

static esp_err_t no_memory(httpd_req_t *req)
{
    return error_page(req, "500 Internal Server Error", "Malo pameti, zkuste to znovu.");
}

static esp_err_t redirect(httpd_req_t *req, const char *to)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", to);
    return httpd_resp_sendstr(req, "");
}

// Parametry za "?" do q. Prazdne nebo neplatne = zadne parametry.
static size_t query_load(httpd_req_t *req, char *q, size_t cap)
{
    q[0] = '\0';
    size_t n = httpd_req_get_url_query_len(req);
    if (n == 0 || n >= cap || httpd_req_get_url_query_str(req, q, cap) != ESP_OK ||
        !form_valid(q, n)) {
        q[0] = '\0';
        return 0;
    }
    return n;
}

// Nahravka z parametru n. false = odpoved uz odesla.
static bool query_rec(httpd_req_t *req, char *q, size_t cap, size_t *qn, char wav[16])
{
    char base[16];
    *qn = query_load(req, q, cap);
    if (form_field(q, *qn, "n", base, sizeof(base)) <= 0 || !wav_from_base(base, wav)) {
        error_page(req, "404 Not Found", "Tahle nahravka neexistuje.");
        return false;
    }
    return true;
}

// ---------------- Katalog ----------------

static bool cat_cb(const store_ent_t *e, void *ctx)
{
    rec_cat_add(ctx, e->id, (uint32_t)e->mtime, (uint32_t)e->size,
                e->ext == STORE_WAV ? REC_F_WAV : REC_F_TXT);
    return true;
}

typedef enum { CAT_OK, CAT_NO_MEM, CAT_IO } cat_result_t;

// Seznam se sestavuje jen po zmene na karte. Nepovedeny vypis se nepouzije.
static cat_result_t cat_refresh(void)
{
    if (!svc_store_card_ok()) {
        s_cat_ok = false;
        return CAT_IO;
    }
    if (s_cat_ok && s_cat_gen == svc_jobs_gen()) {
        return CAT_OK;
    }
    s_cat_ok = false;
    heap_caps_free(s_cat.it);
    s_cat.it = heap_caps_malloc(REC_CAT_TABLE * sizeof(rec_item_t), MALLOC_CAP_SPIRAM);
    if (s_cat.it == NULL) {
        return CAT_NO_MEM;
    }
    int64_t t0 = esp_timer_get_time();
    bool ok = true;
    // Kdyz se obsah karty behem cteni zmeni, jednou se to zopakuje; druha zmena
    // necha gen stary, takze seznam obnovi pristi pozadavek.
    for (int attempt = 0; ok && attempt < 2; attempt++) {
        s_cat_gen = svc_jobs_gen();
        rec_cat_begin(&s_cat);
        ok = svc_store_scan(STORE_WAV, cat_cb, &s_cat) && svc_store_scan(STORE_TXT, cat_cb, &s_cat);
        if (s_cat_gen == svc_jobs_gen()) {
            break;
        }
    }
    if (!ok) {
        heap_caps_free(s_cat.it);
        s_cat.it = NULL;
        return CAT_IO;
    }
    rec_cat_finish(&s_cat);
    size_t keep = (size_t)(s_cat.n > 0 ? s_cat.n : 1) * sizeof(rec_item_t);
    rec_item_t *small = heap_caps_realloc(s_cat.it, keep, MALLOC_CAP_SPIRAM);
    if (small != NULL) {
        s_cat.it = small;
    }
    s_cat_ok = true;
    ESP_LOGI(TAG, "seznam: %d nahravek za %d ms", s_cat.n,
             (int)((esp_timer_get_time() - t0) / 1000));
    return CAT_OK;
}

// ---------------- Seznam a hledani ----------------

typedef struct {
    char       q[QUERY_STR_MAX + 1];        // parametry z adresy
    char       find[REC_QUERY_MAX + 1];     // hledany text
    char       find_url[REC_QUERY_MAX * 3 + 1];
    char       io[IO_BUF];
    char       line[512];
    char       title[88];
    rec_find_t f;
    rec_page_t page;
} list_t;

// Filter by type: FILTER_ALL, TYPE_OTHER or the id of a type.
#define FILTER_ALL (-1)

// Value of the "t" parameter.
static const char *filter_value(int filter, char out[8])
{
    if (filter == FILTER_ALL) {
        return "all";
    }
    if (filter == TYPE_OTHER) {
        return "other";
    }
    snprintf(out, 8, "%u", (unsigned)(uint16_t)filter);
    return out;
}

// Anything unknown (also "rec" and "task" from old bookmarks) = everything.
static int filter_parse(const char *v)
{
    char id[8];
    if (strcmp(v, "other") == 0) {
        return TYPE_OTHER;
    }
    const types_cfg_t *c = svc_types_cfg();
    for (int i = 0; i < c->n; i++) {
        if (strcmp(v, filter_value(c->t[i].id, id)) == 0) {
            return c->t[i].id;
        }
    }
    return FILTER_ALL;
}

static bool match_type(const rec_item_t *it, void *ctx)
{
    char wav[16];
    wav_name(it, wav);
    return svc_types_of(wav) == *(const int *)ctx;
}

// Odkaz na seznam. dir: 'a' novejsi, 'b' starsi, 0 bez mista v seznamu.
static void send_link(page_t *p, list_t *l, int filter, const char *cls, char dir,
                      const rec_item_t *at, const char *text)
{
    char key[24], id[8];
    page_send(p, "<a");
    page_send(p, cls);
    page_send(p, " href=\"/recordings?t=");
    page_send(p, filter_value(filter, id));
    if (l->find_url[0] != '\0') {
        page_send(p, "&amp;q=");
        page_send(p, l->find_url);
    }
    if (dir != 0 && rec_key_format(at, key, sizeof(key)) > 0) {
        page_send(p, dir == 'a' ? "&amp;a=" : "&amp;b=");
        page_send(p, key);
    }
    page_send(p, "\">");
    page_send(p, text);
    page_send(p, "</a>");
}

static void send_row(page_t *p, list_t *l, const rec_item_t *it)
{
    char wav[16], date[24], size[16], label[TYPE_NAME_MAX + 1];
    bool has_wav = (it->flags & REC_F_WAV) != 0;
    bool has_txt = (it->flags & REC_F_TXT) != 0;
    wav_name(it, wav);
    rec_date(has_wav ? (time_t)it->time : saved_date(wav, (time_t)it->time), date, sizeof(date));
    make_title(wav, has_txt, date, l->title, sizeof(l->title));

    snprintf(l->line, sizeof(l->line), "<li><a class=n href=\"/r?n=%.*s\">", base_len(wav), wav);
    page_send(p, l->line);
    page_send_esc_n(p, l->title, strlen(l->title));
    portal_fmt_size(it->size, size, sizeof(size));
    svc_types_label(wav, label, sizeof(label));
    page_send(p, "<br><span class=mut>");
    page_send_esc(p, label);
    snprintf(l->line, sizeof(l->line), "%s%s%s%s</span></a>",
             date[0] ? " &middot; " : "", date,
             has_wav ? " &middot; " : "", has_wav ? size : "");
    page_send(p, l->line);
    if (!has_txt) {
        page_send(p, state_badge(svc_jobs_item_state(wav)));
    }
    if (!has_wav) {
        page_send(p, "<span class='b mut'>Bez zvuku</span>");
    }
    page_send(p, "</li>");
}

typedef struct {
    int  hits;              // indexy v list_t.page.idx
    int  done;              // poradi posledni cele prohledane nahravky (od 1)
    int  last;              // jeji index v katalogu, -1 = zadna
    int  total;
    int  errors;            // neprectene prepisy
} search_t;

typedef enum { SCAN_NO, SCAN_HIT, SCAN_ERROR, SCAN_TIME } scan_t;

static scan_t scan_txt(list_t *l, const char *wav, int64_t deadline)
{
    char path[STORE_PATH_MAX];
    if (!svc_store_sibling_path(wav, STORE_TXT, path, sizeof(path)) || !svc_store_use_begin(wav)) {
        return SCAN_ERROR;
    }
    scan_t r = SCAN_ERROR;
    FILE *f = fopen(path, "rb");
    if (f != NULL) {
        rec_find_reset(&l->f);
        r = SCAN_NO;
        size_t n;
        while (r == SCAN_NO && (n = fread(l->io, 1, sizeof(l->io), f)) > 0) {
            if (rec_find_feed(&l->f, l->io, n)) {
                r = SCAN_HIT;
            } else if (esp_timer_get_time() > deadline) {
                r = SCAN_TIME;
            }
        }
        if (r == SCAN_NO && ferror(f)) {
            r = SCAN_ERROR;
        }
        fclose(f);
    }
    svc_store_use_end(wav);
    return r;
}

// Od nejnovejsich, dokud neni plna stranka nebo nevyprsi cas. Pokracuje se vzdy
// za posledni cele prohledanou nahravkou.
static void search(list_t *l, int filter, const rec_item_t *from, search_t *s)
{
    *s = (search_t){ .last = -1 };
    int64_t deadline = esp_timer_get_time() + SEARCH_MS * 1000LL;
    bool stop = false;
    bool first = true;
    for (int i = 0; i < s_cat.n; i++) {
        const rec_item_t *it = &s_cat.it[i];
        if (filter != FILTER_ALL && !match_type(it, &filter)) {
            continue;
        }
        s->total++;
        if (from != NULL && rec_cmp(it, from) <= 0) {
            s->done = s->total;
            continue;
        }
        if (stop) {
            continue;       // uz jen dopocitat celkovy pocet
        }
        char wav[16];
        wav_name(it, wav);
        rec_find_reset(&l->f);
        scan_t r = rec_find_feed(&l->f, wav, (size_t)base_len(wav)) ? SCAN_HIT : SCAN_NO;
        if (r == SCAN_NO && (it->flags & REC_F_TXT)) {
            // Prvni prepis se docte vzdy, jinak by se hledani mohlo zacyklit.
            r = scan_txt(l, wav, first ? INT64_MAX : deadline);
        }
        first = false;
        if (r == SCAN_TIME) {
            stop = true;
            continue;
        }
        s->errors += (r == SCAN_ERROR);
        if (r == SCAN_HIT) {
            l->page.idx[s->hits++] = i;
        }
        s->done = s->total;
        s->last = i;
        stop = s->hits == REC_CAT_PAGE || esp_timer_get_time() > deadline;
    }
}

static void send_search(page_t *p, list_t *l, int filter, const search_t *s)
{
    if (s->hits > 0) {
        page_send(p, "<ul class=l>");
        for (int i = 0; i < s->hits && !p->failed; i++) {
            send_row(p, l, &s_cat.it[l->page.idx[i]]);
        }
        page_send(p, "</ul>");
    }
    bool rest = s->done < s->total;
    if (s->hits == 0) {
        page_send(p, rest ? "<p class=mut>Zatim nic nenalezeno.</p>"
                          : "<p class=mut>Nic nenalezeno.</p>");
    }
    if (s->errors > 0) {
        snprintf(l->line, sizeof(l->line), "<p class=w>%d prepisu neslo precist.</p>", s->errors);
        page_send(p, l->line);
    }
    snprintf(l->line, sizeof(l->line), "<div class=p><span>Prohledano %d z %d</span>",
             s->done, s->total);
    page_send(p, l->line);
    if (rest && s->last >= 0) {
        send_link(p, l, filter, "", 'b', &s_cat.it[s->last], "Pokracovat v hledani");
    }
    page_send(p, "<a href=/recordings>Zrusit hledani</a></div>");
}

static void send_list(page_t *p, list_t *l, int filter)
{
    const rec_page_t *g = &l->page;
    if (g->total == 0) {
        page_send(p, "<p class=mut>Zadne nahravky.</p>");
        return;
    }
    page_send(p, "<ul class=l>");
    for (int i = 0; i < g->n && !p->failed; i++) {
        send_row(p, l, &s_cat.it[g->idx[i]]);
    }
    page_send(p, "</ul><div class=p>");
    if (g->newer) {
        send_link(p, l, filter, "", 'a', &s_cat.it[g->idx[0]], "&larr; Novejsi");
    }
    snprintf(l->line, sizeof(l->line), "<span class=mut>%d-%d z %d</span>",
             g->first, g->first + g->n - 1, g->total);
    page_send(p, l->line);
    if (g->older) {
        send_link(p, l, filter, "", 'b', &s_cat.it[g->idx[g->n - 1]], "Starsi &rarr;");
    }
    page_send(p, "</div>");
}

static esp_err_t recordings_get_handler(httpd_req_t *req)
{
    if (!svc_wifi_portal_guard(req)) {
        return ESP_OK;
    }
    list_t *l = heap_caps_calloc(1, sizeof(list_t), MALLOC_CAP_SPIRAM);
    if (l == NULL) {
        return no_memory(req);
    }
    size_t qn = query_load(req, l->q, sizeof(l->q));
    char v[24];
    int filter = FILTER_ALL;
    if (form_field(l->q, qn, "t", v, sizeof(v)) > 0) {
        filter = filter_parse(v);
    }
    // Neplatne misto v seznamu = od zacatku.
    rec_item_t key = { 0 };
    rec_dir_t dir = REC_FROM_START;
    if (form_field(l->q, qn, "b", v, sizeof(v)) > 0 && rec_key_parse(v, &key)) {
        dir = REC_OLDER;
    } else if (form_field(l->q, qn, "a", v, sizeof(v)) > 0 && rec_key_parse(v, &key)) {
        dir = REC_NEWER;
    }
    int fl = form_field(l->q, qn, "q", l->find, sizeof(l->find));
    bool find = fl > 0 && rec_find_init(&l->f, l->find);
    bool bad_find = !find && fl != FORM_MISSING && fl != 0;
    if (find) {
        portal_url_encode(l->find, l->find_url, sizeof(l->find_url));
    }

    cat_result_t cr = cat_refresh();
    search_t s = { 0 };
    if (cr == CAT_OK && find) {
        int64_t t0 = esp_timer_get_time();
        search(l, filter, dir == REC_OLDER ? &key : NULL, &s);
        ESP_LOGI(TAG, "hledani: %d nalezu, %d/%d za %d ms", s.hits, s.done, s.total,
                 (int)((esp_timer_get_time() - t0) / 1000));
    } else if (cr == CAT_OK) {
        int64_t t0 = esp_timer_get_time();
        rec_cat_page(&s_cat, filter != FILTER_ALL ? match_type : NULL, &filter, dir, &key, &l->page);
        if (filter != FILTER_ALL) {     // slow only once, svc_types keeps the result
            ESP_LOGI(TAG, "filter: %d/%d in %d ms", l->page.total, s_cat.n,
                     (int)((esp_timer_get_time() - t0) / 1000));
        }
    }

    page_t p;
    page_begin_nav(&p, req, "Nahravky", PAGE_RECORDINGS);
    if (cr != CAT_IO && svc_wifi_portal_server_missing()) {
        page_send(&p, "<p class=card>Jeste nastavte server pro prepis. "
                      "<a href=/server>Nastavit server</a></p>");
    }
    int root = svc_store_root_files();
    if (root > 0) {
        snprintf(l->line, sizeof(l->line),
                 "<p class=card>V koreni SD karty je %d starsich souboru. Presunte je v "
                 "pocitaci skriptem sd-presun.sh.</p>", root);
        page_send(&p, l->line);
    }
    page_send(&p, "<form class=s action=/recordings><input type=hidden name=t value=");
    char id[8];
    page_send(&p, filter_value(filter, id));
    page_send(&p, "><input name=q type=search maxlength=64 aria-label='Hledat v prepisech' "
                  "placeholder='Hledat v prepisech...' value=\"");
    page_send_esc_n(&p, l->find, strlen(l->find));
    page_send(&p, "\"><button>Hledat</button></form><div class=p>");
    send_link(&p, l, FILTER_ALL, filter == FILTER_ALL ? " class=on" : "", 0, NULL, "Vse");
    const types_cfg_t *types = svc_types_cfg();
    for (int i = 0; i < types->n; i++) {    // names have no HTML characters (types_name_ok)
        const rec_type_t *t = &types->t[i];
        send_link(&p, l, t->id, filter == t->id ? " class=on" : "", 0, NULL, t->name);
    }
    send_link(&p, l, TYPE_OTHER, filter == TYPE_OTHER ? " class=on" : "", 0, NULL, "Ostatni");
    page_send(&p, "</div>");
    if (bad_find) {
        page_send(&p, "<p class=w>Zadejte aspon 2 znaky, nejvys 64 bajtu.</p>");
    }
    if (cr == CAT_NO_MEM) {
        page_send(&p, "<p class=w>Malo pameti, zkuste to znovu.</p>");
    } else if (cr == CAT_IO) {
        page_send(&p, "<p class=w>SD karta neni dostupna.</p>");
    } else {
        if (find) {
            send_search(&p, l, filter, &s);
        } else {
            send_list(&p, l, filter);
        }
        if (s_cat.more) {
            page_send(&p, "<p class=mut>Zobrazeno 2000 nejnovejsich nahravek.</p>");
        }
    }
    free(l);
    return page_end(&p);
}

// ---------------- Detail ----------------

typedef struct {
    char q[QUERY_STR_MAX + 1];
    char io[IO_BUF];
    char title[164];
} detail_t;

// Text od `off`, nejvys TXT_PART. Vraci misto, kde pokracuje dalsi cast (0 = konec).
static uint32_t send_txt(page_t *p, char *io, const char *wav, uint32_t off, uint32_t size)
{
    char path[STORE_PATH_MAX];
    if (!svc_store_sibling_path(wav, STORE_TXT, path, sizeof(path)) || !svc_store_use_begin(wav)) {
        page_send(p, "<p class=w>Nahravka se prave maze.</p>");
        return 0;
    }
    uint32_t pos = off;
    bool ok = false;
    FILE *f = fopen(path, "rb");
    if (f != NULL) {
        ok = fseek(f, (long)off, SEEK_SET) == 0;
        uint32_t end = (size - off > TXT_PART) ? off + TXT_PART : size;
        page_send(p, "<div class=t id=t>");
        while (ok && pos < end && !p->failed) {
            size_t want = end - pos < IO_BUF ? end - pos : IO_BUF;
            size_t n = fread(io, 1, want, f);
            if (n == 0) {
                ok = false;     // kratsi, nez rika zaznam na karte, nebo chyba cteni
                break;
            }
            size_t skip = 0;    // odkaz doprostred znaku
            while (pos == off && off > 0 && skip < n && skip < 3 && ((unsigned char)io[skip] & 0xC0) == 0x80) {
                skip++;
            }
            if (pos + n == end && end < size) {
                n = rec_cut(io, n);     // dalsi cast zacne celym znakem
                end = pos + (uint32_t)n;
            }
            page_send_esc_n(p, io + skip, n > skip ? n - skip : 0);
            pos += (uint32_t)n;
        }
        page_send(p, "</div>");
        fclose(f);
    }
    svc_store_use_end(wav);
    if (!ok) {
        page_send(p, "<p class=w>Prepis se nepodarilo precist cely.</p>");
        return 0;
    }
    return pos < size ? pos : 0;
}

static const char *no_txt_text(const del_view_t *v)
{
    switch (v->state) {
    case JOB_UI_ON_WEB: return "Prepis je jen na webu InkScriptio, zarizeni ho nestahlo.";
    case JOB_UI_ERROR:  return "Prepis se nepodaril.";
    case JOB_UI_NO_TXT:
        return v->inf_bad ? "Pomocny soubor nahravky je poskozeny, proto se sama neodesle."
                          : "Prepis byl ze zarizeni smazany.";
    default:
        return v->no_server ? "Prepis neni: zarizeni nema nastaveny server."
                            : "Prepis jeste neni hotovy.";
    }
}

static uint32_t parse_offset(const char *q, size_t qn, uint32_t size)
{
    char v[12];
    if (form_field(q, qn, "o", v, sizeof(v)) <= 0 || strspn(v, "0123456789") != strlen(v)) {
        return 0;
    }
    unsigned long long o = strtoull(v, NULL, 10);
    return o < size ? (uint32_t)o : 0;
}

static void send_stamp_form(page_t *p, const char *action, const char *wav, const del_view_t *v)
{
    char line[200];
    snprintf(line, sizeof(line), "<form class=card method=POST action=%s>"
             "<input type=hidden name=n value=%.*s><input type=hidden name=s value=%08lx>",
             action, base_len(wav), wav, (unsigned long)svc_jobs_stamp(wav, v));
    page_send(p, line);
}

static void send_retry(page_t *p, const char *wav, const del_view_t *v)
{
    if (v->state != JOB_UI_NO_TXT || !v->wav || v->inf_bad || v->leftover || v->io_error) {
        return;
    }
    send_stamp_form(p, "/redo", wav, v);
    page_send(p, "<p class=mut>InkScriptio vrati puvodni prepis, pokud ho jeste ma. Jinak "
                 "vznikne novy. Pri pouziti OpenAI se zvuk odesle znovu a vznikne novy, "
                 "placeny prepis.</p><button class=q>Ziskat prepis znovu</button></form>");
}

// Player and WAV download. The audio server sends one transfer at a time, so a
// running download (even from another device) keeps playback waiting silently:
// the page says so and offers to stop it.
static void send_player(page_t *p, httpd_req_t *req, const char *wav)
{
    char url[AUDIO_URL_MAX], busy[16], line[320];
    int pct;
    uint32_t id;
    if (!audio_srv_url(req, wav, false, url, sizeof(url))) {
        page_send(p, "<p class=mut>Prehravani ted neni dostupne.</p>");
        return;
    }
    page_send(p, "<audio id=a controls controlslist=nodownload preload=none style='width:100%' src=\"");
    page_send(p, url);
    page_send(p, "\"></audio><p id=e class=w hidden></p><script>"
                 "(function(){var a=document.getElementById('a'),e=document.getElementById('e'),t;"
                 "function say(s){clearTimeout(t);e.textContent=s;e.hidden=!s}"
                 "a.onplay=a.onwaiting=function(){clearTimeout(t);t=setTimeout(function(){"
                 "say('Zvuk se zatim nenacetl. Nactete stranku znovu, ukaze se, jestli se prave "
                 "neco stahuje.')},3000)};"
                 "a.onplaying=function(){say('')};a.onpause=function(){clearTimeout(t)};"
                 "a.onerror=function(){say('Zvuk ted nejde prehrat. Zarizeni mozna prave nahrava, "
                 "nebo spi (probudite ho tlacitkem PWR). Zkuste to za chvili a nactete stranku znovu.')}})()</script>");
    if (audio_srv_download(busy, &pct, &id)) {
        snprintf(line, sizeof(line), "<form method=post action=/audio-stop><p class=w>Prave se "
                 "stahuje %.*s (%d %%). Prehrat pujde, az to skonci.</p>"
                 "<input type=hidden name=n value=%.*s><input type=hidden name=s value=%08lx>"
                 "<button class=q>Zastavit stahovani</button></form>",
                 base_len(busy), busy, pct, base_len(wav), wav, (unsigned long)id);
        page_send(p, line);
    }
    if (audio_srv_url(req, wav, true, url, sizeof(url))) {
        page_send(p, "<p class=mut>Behem stahovani zvuku nejde prehravat.</p>"
                     "<a class='btn q' href=\"");
        page_send(p, url);
        page_send(p, "\">Stahnout WAV</a> ");
    }
}

static esp_err_t detail_get_handler(httpd_req_t *req)
{
    if (!svc_wifi_portal_guard(req)) {
        return ESP_OK;
    }
    detail_t *d = heap_caps_malloc(sizeof(detail_t), MALLOC_CAP_SPIRAM);
    if (d == NULL) {
        return no_memory(req);
    }
    char wav[16];
    size_t qn;
    if (!query_rec(req, d->q, sizeof(d->q), &qn, wav)) {
        free(d);
        return ESP_OK;
    }
    del_view_t v;
    svc_jobs_view(wav, &v);
    if (!v.wav && !v.txt) {
        free(d);
        return v.io_error ? error_page(req, "503 Service Unavailable", "SD karta neni dostupna.")
                          : error_page(req, "404 Not Found", "Tahle nahravka v zarizeni uz neni.");
    }
    char date[24], size[16], dur[16], line[320];
    const int bl = base_len(wav);
    rec_date(v.wav ? (time_t)v.wav_time : saved_date(wav, (time_t)v.txt_time), date, sizeof(date));
    make_title(wav, v.txt, date, d->title, sizeof(d->title));
    portal_fmt_size(v.wav_size, size, sizeof(size));
    rec_duration(v.wav_size, dur, sizeof(dur));

    page_t p;
    page_begin_nav(&p, req, "Nahravka", PAGE_RECORDINGS);
    page_send(&p, "<p><a href=/recordings>&larr; Nahravky</a></p><div class=card><h2>");
    page_send_esc_n(&p, d->title, strlen(d->title));
    page_send(&p, "</h2><p class=mut>");
    char label[TYPE_NAME_MAX + 1];
    svc_types_label(wav, label, sizeof(label));
    page_send_esc(&p, label);
    snprintf(line, sizeof(line), "%s%s &middot; %s%s%s &middot; %.*s</p>",
             date[0] ? " &middot; " : "", date,
             v.wav ? size : "bez zvuku", v.wav ? " &middot; " : "", v.wav ? dur : "", bl, wav);
    page_send(&p, line);
    if (v.io_error) {
        page_send(&p, "<p class=w>Cast udaju se z SD karty nepodarilo precist.</p>");
    }
    if (v.wav) {
        send_player(&p, req, wav);
    }
    if (v.txt) {
        snprintf(line, sizeof(line), "<a class='btn q' href=\"/rec?f=%.*s.txt\">Stahnout TXT</a> ", bl, wav);
        page_send(&p, line);
    }
    snprintf(line, sizeof(line), "<a class='btn q' href=\"/delete?n=%.*s\">Smazat...</a></div>", bl, wav);
    page_send(&p, line);

    if (!v.txt) {
        page_send(&p, "<p class=card>");
        page_send(&p, no_txt_text(&v));
        page_send(&p, "</p>");
        send_retry(&p, wav, &v);
    } else {
        uint32_t off = parse_offset(d->q, qn, v.txt_size);
        bool parts = off > 0 || v.txt_size > TXT_PART;
        page_send(&p, "<div class=card><div class=p><b>Prepis</b>"
                      "<button class=q style='margin:0 0 0 auto' onclick=\"var r=document.createRange(),"
                      "s=getSelection();r.selectNodeContents(document.getElementById('t'));"
                      "s.removeAllRanges();s.addRange(r);this.textContent="
                      "document.execCommand('copy')?'Zkopirovano':'Oznaceno, zkopirujte'\">");
        page_send(&p, parts ? "Kopirovat tuto cast</button></div>" : "Kopirovat</button></div>");
        uint32_t next = v.txt_size > 0 ? send_txt(&p, d->io, wav, off, v.txt_size) : 0;
        if (v.txt_size == 0) {
            page_send(&p, "<p class=mut>(prazdny prepis)</p>");
        }
        page_send(&p, "</div>");
        if (parts) {
            page_send(&p, "<div class=p>");
            if (off > 0) {
                snprintf(line, sizeof(line), "<a href=\"/r?n=%.*s\">Od zacatku</a>", bl, wav);
                page_send(&p, line);
            }
            if (next > 0) {
                snprintf(line, sizeof(line), "<a href=\"/r?n=%.*s&amp;o=%lu\">Dalsi cast &rarr;</a>",
                         bl, wav, (unsigned long)next);
                page_send(&p, line);
            }
            page_send(&p, "</div>");
        }
    }
    free(d);
    return page_end(&p);
}

// ---------------- Stazeni ----------------

static esp_err_t download_get_handler(httpd_req_t *req)
{
    if (!svc_wifi_portal_guard(req)) {
        return ESP_OK;
    }
    char *buf = malloc(IO_BUF);
    if (buf == NULL) {
        return no_memory(req);
    }
    // Only audio and transcript; the name is built again from the number, so it
    // can never be a path or a file with secrets.
    char f[24], name[24], path[STORE_PATH_MAX];
    store_id_t id;
    store_ext_t ext;
    size_t qn = query_load(req, buf, IO_BUF);
    if (form_field(buf, qn, "f", f, sizeof(f)) <= 0 || !store_name_parse(f, &id, &ext) ||
        (ext != STORE_WAV && ext != STORE_TXT)) {
        free(buf);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Neplatny nazev nahravky.");
        return ESP_FAIL;
    }
    snprintf(name, sizeof(name), "%s_%04d.%s", id.kind == STORE_KIND_TASK ? "task" : "rec",
             id.index % 10000, ext == STORE_WAV ? "wav" : "txt");
    if (ext == STORE_WAV) {     // audio only ever leaves through the audio server
        char url[AUDIO_URL_MAX];
        free(buf);
        return audio_srv_url(req, name, true, url, sizeof(url)) ? redirect(req, url)
            : error_page(req, "503 Service Unavailable", "Stahovani zvuku ted neni dostupne.");
    }
    if (!svc_store_file_path(name, path, sizeof(path)) || !svc_store_use_begin(name)) {
        free(buf);
        return error_page(req, "503 Service Unavailable", "Nahravka se prave maze.");
    }
    esp_err_t r;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        r = error_page(req, "404 Not Found", "Tenhle soubor v zarizeni neni.");
    } else {
        char disp[64];
        snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", name);
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_set_hdr(req, "Content-Disposition", disp);
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        r = ESP_OK;
        size_t n;
        while (r == ESP_OK && (n = fread(buf, 1, IO_BUF, file)) > 0) {
            r = httpd_resp_send_chunk(req, buf, (ssize_t)n);
            svc_wifi_portal_used();
        }
        if (r == ESP_OK && ferror(file)) {
            ESP_LOGE(TAG, "%s: chyba cteni pri stahovani", name);
            r = ESP_FAIL;
        }
        fclose(file);
        // Pri chybe se odpoved neukonci a spojeni zavre: neuplny soubor se pak
        // v prohlizeci netvari jako cely.
        if (r == ESP_OK) {
            r = httpd_resp_send_chunk(req, NULL, 0);
        }
    }
    svc_store_use_end(name);
    free(buf);
    return r == ESP_OK ? ESP_OK : ESP_FAIL;
}

// ---------------- Mazani ----------------

typedef struct {
    del_what_t what;
    const char *value;
    const char *text;
} del_opt_t;

static const del_opt_t s_opts[] = {
    { DEL_ALL, "all", "<b>Vse</b> - v zarizeni nezustane nic" },
    { DEL_WAV, "wav", "<b>Jen zvuk</b> - prepis zustane" },
    { DEL_TXT, "txt", "<b>Jen prepis</b> - zvuk zustane a sam se znovu neodesle" },
};
#define OPT_COUNT (sizeof(s_opts) / sizeof(s_opts[0]))

static const char *blocked_text(const del_view_t *v)
{
    if (v->io_error) {
        return "Udaje o nahravce se z SD karty nepodarilo precist, proto ji ted smazat nejde.";
    }
    // busy prvni: rozepsany .tmp fronty neni zbytek po vypadku
    if (v->busy) {
        return "Zarizeni prave nahrava nebo s nahravkou pracuje, zkuste to za chvili.";
    }
    if (v->leftover) {
        return "Vedle nahravky zustal nedokonceny soubor po vypadku. Vlozte SD kartu do pocitace, "
               "nejdriv na ni spustte kontrolu disku a pak ve slozkach recordings, transcripts "
               "a system smazte soubory teto nahravky koncici na .part nebo .tmp.";
    }
    return "Nahravka jeste ceka na prepis. Smazat pujde, az bude prepis hotovy.";
}

// Co je na serveru, tvrdi stranka jen podle toho, co ma zarizeni zapsane.
static void send_server_note(page_t *p, const char *wav, const del_view_t *v)
{
    char job[64];
    if (v->openai) {
        page_send(p, "<p class=mut>Prepis je z OpenAI, InkScriptio kopii nema.</p>");
        return;
    }
    if (v->state == JOB_UI_ON_WEB) {    // server ji uz mel, cislo ulohy zarizeni nezna
        page_send(p, "<p class=mut>Nahravka uz je na InkScriptio. "
                     "Maze se jen ze zarizeni, na serveru zustane.</p>");
        return;
    }
    bool sent = svc_store_inf_get(wav, "job", job, sizeof(job)) == STORE_INF_OK && job[0] != '\0';
    page_send(p, sent ? "<p class=mut>Nahravka se odeslala na InkScriptio. Jestli tam porad je, "
                        "zarizeni neoveruje. Maze se jen ze zarizeni, na serveru zustane.</p>"
                      : "<p class=mut>Zarizeni nevi, jestli je nahravka i na serveru. "
                        "Maze se jen ze zarizeni, pokud na serveru je, zustane tam.</p>");
}

static esp_err_t send_delete_page(httpd_req_t *req, const char *wav, const char *note)
{
    del_view_t v;
    svc_jobs_view(wav, &v);
    if (!v.wav && !v.txt && !v.io_error) {
        return error_page(req, "404 Not Found", "Tahle nahravka v zarizeni uz neni.");
    }
    char date[24], title[88], line[256];
    const int bl = base_len(wav);
    rec_date(v.wav ? (time_t)v.wav_time : saved_date(wav, (time_t)v.txt_time), date, sizeof(date));
    make_title(wav, v.txt, date, title, sizeof(title));

    page_t p;
    page_begin_nav(&p, req, "Smazat nahravku", PAGE_RECORDINGS);
    snprintf(line, sizeof(line), "<p><a href=\"/r?n=%.*s\">&larr; Zpet</a></p>", bl, wav);
    page_send(&p, line);
    if (note != NULL) {
        page_send(&p, "<p class=w>");
        page_send(&p, note);
        page_send(&p, "</p>");
    }
    page_send(&p, "<p><b>");
    page_send_esc_n(&p, title, strlen(title));
    page_send(&p, "</b><br><span class=mut>");
    char label[TYPE_NAME_MAX + 1];
    svc_types_label(wav, label, sizeof(label));
    page_send_esc(&p, label);
    snprintf(line, sizeof(line), "%s%s &middot; %.*s</span></p>",
             date[0] ? " &middot; " : "", date, bl, wav);
    page_send(&p, line);

    unsigned mask = del_allowed(&v);
    if (mask == 0) {
        page_send(&p, "<p class=card>");
        page_send(&p, blocked_text(&v));
        page_send(&p, "</p>");
    } else {
        send_stamp_form(&p, "/delete", wav, &v);
        bool single = (mask & (mask - 1)) == 0;
        for (size_t i = 0; i < OPT_COUNT; i++) {
            if (!(mask & (unsigned)s_opts[i].what)) {
                continue;
            }
            page_send(&p, single ? "<input type=hidden name=w value="
                                 : "<label class=c><input type=radio name=w required value=");
            page_send(&p, s_opts[i].value);
            page_send(&p, single ? "><p>" : "><span>");
            page_send(&p, s_opts[i].text);
            page_send(&p, single ? "</p>" : "</span></label>");
        }
        if (del_needs_warning(&v)) {
            page_send(&p, v.wav && v.txt ? "<p class=w>Prepis je prazdny. Smazanim zvuku muzete "
                                           "o nahravku prijit uplne.</p>"
                        : v.wav ? "<p class=w>Prepis v zarizeni neni. Smazanim zvuku muzete "
                                  "o nahravku prijit uplne.</p>"
                                : "<p class=w>Zvuk uz v zarizeni neni. Smazanim prepisu muzete "
                                  "o nahravku prijit uplne.</p>");
        }
        send_server_note(&p, wav, &v);
        page_send(&p, "<button class=sec>Smazat ze zarizeni</button></form>");
    }
    return page_end(&p);
}

static esp_err_t delete_get_handler(httpd_req_t *req)
{
    if (!svc_wifi_portal_guard(req)) {
        return ESP_OK;
    }
    char *q = malloc(QUERY_STR_MAX + 1);
    if (q == NULL) {
        return no_memory(req);
    }
    char wav[16];
    size_t qn;
    bool ok = query_rec(req, q, QUERY_STR_MAX + 1, &qn, wav);
    free(q);
    return ok ? send_delete_page(req, wav, NULL) : ESP_OK;
}

typedef struct {
    char     wav[16];
    uint32_t stamp;
    char     what[4];
} change_form_t;

// Spolecny vstup zmenovych pozadavku: prihlaseni, puvod, cely formular.
// false = odpoved uz odesla (nebo spojeni spadlo), *ret vratit z handleru.
static bool read_change(httpd_req_t *req, change_form_t *c, esp_err_t *ret)
{
    *ret = ESP_FAIL;    // telo nemusi byt prectene -> spojeni zavrit
    if (!svc_wifi_portal_guard(req)) {
        return false;
    }
    if (!svc_wifi_portal_same_origin(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN,
                            "Pozadavek odmitnut. Otevrete portal pres IP adresu zarizeni.");
        return false;
    }
    char ctype[48] = "";
    static const char form[] = "application/x-www-form-urlencoded";
    if (httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype)) != ESP_OK ||
        strncasecmp(ctype, form, sizeof(form) - 1) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Neplatny formular.");
        return false;
    }
    if (req->content_len > FORM_MAX) {
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "Formular je prilis dlouhy.");
        return false;
    }
    char body[FORM_MAX + 1];
    size_t got = 0;
    int64_t deadline = esp_timer_get_time() + FORM_MS * 1000LL;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0 || esp_timer_get_time() > deadline) {
            return false;
        }
        got += (size_t)n;
    }
    char base[16], s[12];
    c->what[0] = '\0';
    if (!form_valid(body, got) || form_field(body, got, "n", base, sizeof(base)) <= 0 ||
        !wav_from_base(base, c->wav) || form_field(body, got, "s", s, sizeof(s)) != 8 ||
        strspn(s, "0123456789abcdef") != 8 ||
        form_field(body, got, "w", c->what, sizeof(c->what)) == FORM_BAD) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Neplatny formular.");
        return false;
    }
    c->stamp = (uint32_t)strtoul(s, NULL, 16);
    return true;
}

static esp_err_t to_detail(httpd_req_t *req, const char *wav)
{
    char to[32];
    snprintf(to, sizeof(to), "/r?n=%.*s", base_len(wav), wav);
    return redirect(req, to);
}

// Neuspech zmeny; CHANGED resi volajici.
static esp_err_t change_error(httpd_req_t *req, svc_del_result_t r, const char *io_text)
{
    return error_page(req, r == SVC_DEL_IO ? "500 Internal Server Error" : "409 Conflict",
        r == SVC_DEL_BUSY ? "Zarizeni prave nahrava nebo s nahravkou pracuje, zkuste to za chvili." :
        r == SVC_DEL_IO   ? io_text : "Novy prepis teto nahravky ted ziskat nejde.");
}

static esp_err_t delete_post_handler(httpd_req_t *req)
{
    change_form_t c;
    esp_err_t ret;
    if (!read_change(req, &c, &ret)) {
        return ret;
    }
    const del_opt_t *opt = NULL;
    for (size_t i = 0; i < OPT_COUNT; i++) {
        if (strcmp(c.what, s_opts[i].value) == 0) {
            opt = &s_opts[i];
        }
    }
    if (opt == NULL) {
        return send_delete_page(req, c.wav, "Vyberte, co se ma smazat.");
    }
    svc_del_result_t r = svc_jobs_delete(c.wav, opt->what, c.stamp);
    if (r == SVC_DEL_CHANGED) {
        return send_delete_page(req, c.wav, "Nahravka se mezitim zmenila, nic se nesmazalo.");
    }
    if (r == SVC_DEL_REFUSED) {     // stranka vypise i duvod
        return send_delete_page(req, c.wav, "Tuhle nahravku ted smazat nejde.");
    }
    if (r != SVC_DEL_OK) {
        return change_error(req, r, "Mazani se nedokoncilo, zkontrolujte SD kartu.");
    }
    return opt->what == DEL_ALL ? redirect(req, "/recordings") : to_detail(req, c.wav);
}

static esp_err_t redo_post_handler(httpd_req_t *req)
{
    change_form_t c;
    esp_err_t ret;
    if (!read_change(req, &c, &ret)) {
        return ret;
    }
    svc_del_result_t r = svc_jobs_retry_txt(c.wav, c.stamp);
    return (r == SVC_DEL_OK || r == SVC_DEL_CHANGED) ? to_detail(req, c.wav)
        : change_error(req, r, "Zmenu se nepodarilo zapsat, zkontrolujte SD kartu.");
}

// Same checks as a change of a recording; "n" is the page to return to.
static esp_err_t audio_stop_post_handler(httpd_req_t *req)
{
    change_form_t c;
    esp_err_t ret;
    if (!read_change(req, &c, &ret)) {
        return ret;
    }
    audio_srv_stop_download(c.stamp);
    char wav[16];
    int pct;
    uint32_t id;
    for (int i = 0; i < 50 && audio_srv_download(wav, &pct, &id) && id == c.stamp; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));      // so that the page no longer shows it
    }
    return to_detail(req, c.wav);
}

// ---------------- Registrace ----------------

static esp_err_t register_pages(httpd_handle_t h)
{
    static const httpd_uri_t pages[] = {
        { .uri = "/recordings", .method = HTTP_GET,  .handler = recordings_get_handler },
        { .uri = "/r",          .method = HTTP_GET,  .handler = detail_get_handler },
        { .uri = "/rec",        .method = HTTP_GET,  .handler = download_get_handler },
        { .uri = "/delete",     .method = HTTP_GET,  .handler = delete_get_handler },
        { .uri = "/delete",     .method = HTTP_POST, .handler = delete_post_handler },
        { .uri = "/redo",       .method = HTTP_POST, .handler = redo_post_handler },
        { .uri = "/audio-stop", .method = HTTP_POST, .handler = audio_stop_post_handler },
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        esp_err_t err = httpd_register_uri_handler(h, &pages[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

void svc_portal_init(void)
{
    svc_wifi_set_portal_ext(register_pages, audio_srv_start);
}

#include "svc_wifi.h"
#include "portal_html.h"

#include <string.h>
#include <strings.h>   // strcasecmp, strncasecmp
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "nvs.h"
#include "esp_log.h"
#include "lwip/sockets.h"

static const char *TAG = "svc_wifi";

#define NVS_NS          "wificfg"
#define NVS_KEY_SSID    "ssid"
#define NVS_KEY_PASS    "pass"
#define STA_MAX_RETRY   5
#define STA_TIMEOUT_MS  15000
// Kolik reconnect pokusu po ztrate JIZ navazaneho spojeni (nez zustane offline).
// Zamerne male - po vycerpani se ceka na reboot / svc_wifi_reconnect() (tlacitko,
// menu). BUDOUCI battery optimalizace: WiFi drzet zaplou jen po dobu uploadu
// nahravek, pak vypnout; tady se pak doladi cadence/strop. TUNE ZDE.
#define WIFI_RECONNECT_MAX 3

#define BIT_CONNECTED   BIT0
#define BIT_FAILED      BIT1

static EventGroupHandle_t s_events = NULL;
static svc_wifi_state_t s_state = SVC_WIFI_DISCONNECTED;
static httpd_handle_t s_httpd = NULL;
static int s_retry = 0;
static bool s_started = false;   // esp_wifi_start() uz probehl
static bool s_reconnecting = false;  // true = retryujeme ztracene NAVAZANE spojeni
                                     // (jina cap + NEpadat do portalu, viz handler)

// Web portal (STA rezim): zap/vyp + heslo (Basic Auth) z /sdcard/device.txt.
static bool s_web_enabled = true;
static char s_web_pass[48] = "noter1234";
static char s_expected_auth[96];   // "Basic <base64(admin:heslo)>"

static void start_httpd(void);   // forward decl (spousti se v STA i portal rezimu)
static void web_load_cfg(void);  // nacte web_portal/web_pass z device.txt

// ---------------- NVS credentials ----------------

static esp_err_t creds_load(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_get_str(h, NVS_KEY_SSID, ssid, &ssid_len);
    if (err == ESP_OK) {
        err = nvs_get_str(h, NVS_KEY_PASS, pass, &pass_len);
    }
    nvs_close(h);
    return err;
}

static esp_err_t creds_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, NVS_KEY_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, NVS_KEY_PASS, pass);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t svc_wifi_clear_credentials(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_all(h);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// Nacteni credentials ze souboru /sdcard/wifi.txt (format: radky "ssid=..." a
// "pass=..."). Vraci ESP_OK jen pokud je nacteno neprazdne SSID.
static esp_err_t creds_from_file(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    FILE *f = fopen(SVC_WIFI_CONFIG_FILE, "r");
    if (f == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    ssid[0] = '\0';
    pass[0] = '\0';
    char line[128];
    while (fgets(line, sizeof(line), f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "ssid=", 5) == 0) {
            strncpy(ssid, line + 5, ssid_len - 1);
            ssid[ssid_len - 1] = '\0';
        } else if (strncmp(line, "pass=", 5) == 0) {
            // KONVENCE: heslo je tajemstvi -> NIKDY nelogovat plaintextem
            // (SSID neni tajne - AP ho broadcastuje - to logovat lze).
            strncpy(pass, line + 5, pass_len - 1);
            pass[pass_len - 1] = '\0';
        }
    }
    fclose(f);
    return (ssid[0] != '\0') ? ESP_OK : ESP_ERR_NOT_FOUND;
}

// ---------------- WiFi events ----------------

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        // Connect jen kdyz aktivne pripojujeme (ne v portal/idle rezimu).
        if (s_state == SVC_WIFI_CONNECTING) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_state == SVC_WIFI_CONNECTED) {
            // Ztrata JIZ navazaneho spojeni (napr. zmizel AP). Prejdi do CONNECTING
            // -> svc_wifi_is_connected() hned vraci false (gating v svc_jobs zabere,
            // nepali pokusy), pak omezeny pocet reconnect pokusu. Sit je znama-dobra,
            // takze NEpadat do SoftAP portalu.
            ESP_LOGW(TAG, "lost connection -> reconnecting");
            s_state = SVC_WIFI_CONNECTING;
            s_reconnecting = true;
            s_retry = 0;
            xEventGroupClearBits(s_events, BIT_CONNECTED);
            esp_wifi_connect();
            return;
        }
        // V portal/idle rezimu neretryuj a neprepisuj stav.
        if (s_state != SVC_WIFI_CONNECTING) {
            return;
        }
        int cap = s_reconnecting ? WIFI_RECONNECT_MAX : STA_MAX_RETRY;
        if (s_retry < cap) {
            s_retry++;
            esp_wifi_connect();
        } else if (s_reconnecting) {
            // Reconnect ztraceneho spojeni vycerpan -> zustat offline (NE portal).
            // Dalsi pokus vynuti reboot nebo svc_wifi_reconnect() (tlacitko/menu).
            ESP_LOGW(TAG, "reconnect vycerpan, zustavam offline (nutny reboot/reconnect)");
            s_state = SVC_WIFI_DISCONNECTED;
            s_reconnecting = false;
        } else {
            // Pocatecni connect selhal -> svc_wifi_start dostane BIT_FAILED -> portal.
            s_state = SVC_WIFI_DISCONNECTED;
            xEventGroupSetBits(s_events, BIT_FAILED);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        // Lehky handler (mensi stack) - jen stav+bit. Web/httpd startuje az
        // svc_wifi_start v normalnim kontextu (SD I/O + mbedtls potrebuji stack).
        if (s_state == SVC_WIFI_PROVISIONING) {
            // Opozdeny event z pokusu pred prechodem do portalu - neprepisuj stav
            // (setup stranka i /save se ridi stavem PROVISIONING).
            return;
        }
        s_retry = 0;
        s_reconnecting = false;
        s_state = SVC_WIFI_CONNECTED;
        xEventGroupSetBits(s_events, BIT_CONNECTED);
    }
}

esp_err_t svc_wifi_init(void)
{
    s_events = xEventGroupCreate();
    if (s_events == NULL) {
        return ESP_ERR_NO_MEM;
    }
    ESP_ERROR_CHECK(esp_netif_init());

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {   // muze byt uz vytvoreny jinde
        return err;
    }

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    return ESP_OK;
}

static esp_err_t connect_sta(const char *ssid, const char *pass)
{
    s_state = SVC_WIFI_CONNECTING;
    s_retry = 0;
    s_reconnecting = false;   // pocatecni connect (ne reconnect ztraceneho spojeni)
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);

    wifi_config_t wc = {0};
    // Driver bere SSID 32 B a heslo 64 B i bez ukoncovaci NUL (pole je vynulovane).
    memcpy(wc.sta.ssid, ssid, strnlen(ssid, sizeof(wc.sta.ssid)));
    memcpy(wc.sta.password, pass, strnlen(pass, sizeof(wc.sta.password)));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    // POZOR: uzivatelske SSID/heslo -> zadny ESP_ERROR_CHECK (neplatne heslo
    // = ESP_ERR_WIFI_PASSWORD -> abort -> boot-loop, protoze cteme tentyz zdroj).
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_config failed: %s", esp_err_to_name(err));
        return err;
    }

    if (!s_started) {
        ESP_ERROR_CHECK(esp_wifi_start());   // STA_START -> handler zavola connect
        s_started = true;
    } else {
        esp_wifi_connect();                  // driver uz bezi -> connect primo
    }

    EventBits_t bits = xEventGroupWaitBits(s_events, BIT_CONNECTED | BIT_FAILED,
                                           pdFALSE, pdFALSE, pdMS_TO_TICKS(STA_TIMEOUT_MS));
    if (bits & BIT_CONNECTED) {
        ESP_LOGI(TAG, "connected to '%s'", ssid);
        return ESP_OK;
    }
    ESP_LOGW(TAG, "STA connect to '%s' failed", ssid);
    return ESP_FAIL;
}

// ---------------- Provisioning portal ----------------

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Vraci false, kdyz vstup obsahuje %00 (dekodovana hodnota by se tise usekla).
static bool urldecode(char *s)
{
    bool ok = true;
    char *d = s;
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            int hi = hex_val(s[1]);
            int lo = hex_val(s[2]);
            if (hi >= 0 && lo >= 0) {
                if (hi == 0 && lo == 0) {
                    ok = false;
                }
                *d++ = (char)((hi << 4) | lo);
                s += 3;
                continue;
            }
        }
        if (*s == '+') {
            *d++ = ' ';
            s++;
            continue;
        }
        *d++ = *s++;
    }
    *d = '\0';
    return ok;
}

// ---------------- Web portal: konfigurace + Basic Auth ----------------

static void web_build_auth(void)
{
    char cred[80];
    int n = snprintf(cred, sizeof(cred), "admin:%s", s_web_pass);
    unsigned char b64[128];
    size_t olen = 0;
    if (mbedtls_base64_encode(b64, sizeof(b64), &olen,
                              (const unsigned char *)cred, n) == 0) {
        snprintf(s_expected_auth, sizeof(s_expected_auth), "Basic %.*s", (int)olen, b64);
    }
}

// Nacte web_portal (on/off) a web_pass z /sdcard/device.txt.
static void web_load_cfg(void)
{
    FILE *f = fopen("/sdcard/device.txt", "r");
    if (f != NULL) {
        char line[128];
        while (fgets(line, sizeof(line), f) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "web_portal=", 11) == 0) {
                s_web_enabled = (strcmp(line + 11, "off") != 0);
            } else if (strncmp(line, "web_pass=", 9) == 0) {
                // KONVENCE: heslo portalu je tajemstvi -> NIKDY nelogovat plaintextem
                strlcpy(s_web_pass, line + 9, sizeof(s_web_pass));
            }
        }
        fclose(f);
    }
    web_build_auth();
}

// V provisioning (AP) rezimu bez hesla (prvni setup). V STA vse pod zamkem.
static bool auth_ok(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return true;
    }
    char hdr[128];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK) {
        return false;
    }
    return strcmp(hdr, s_expected_auth) == 0;
}

static esp_err_t send_401(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"AI-NOTER\"");
    httpd_resp_sendstr(req, "Auth required");
    return ESP_OK;
}

// ---------------- Web portal: sdilena sablona stranky ----------------

// Stranka se posila po kusech (chunked). Kdyz kus selze (klient zavrel
// spojeni), dalsi kusy se preskoci a handler vrati ESP_FAIL (httpd zavre socket).
typedef struct {
    httpd_req_t *req;
    bool failed;
} page_t;

static void page_send(page_t *p, const char *s)
{
    if (p->failed || s == NULL || s[0] == '\0') {
        return;   // prazdny kus by ukoncil chunked odpoved
    }
    if (httpd_resp_sendstr_chunk(p->req, s) != ESP_OK) {
        p->failed = true;
    }
}

// Text z nedoveryhodneho zdroje (SSID ze skenu) - HTML escape. 32 B SSID -> max 192 B.
static void page_send_esc(page_t *p, const char *s)
{
    char esc[200];
    portal_html_escape(s, esc, sizeof(esc));
    page_send(p, esc);
}

// title je konstanta z kodu (ne vstup uzivatele).
static void page_begin(page_t *p, httpd_req_t *req, const char *title)
{
    p->req = req;
    p->failed = false;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    page_send(p,
        "<!DOCTYPE html><html lang=cs><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<meta name=color-scheme content='light dark'><title>");
    page_send(p, title);
    page_send(p, "</title><style>");
    page_send(p, portal_html_css);
    page_send(p, "</style></head><body><main><h1>");
    page_send(p, title);
    page_send(p, "</h1>");
}

static esp_err_t page_end(page_t *p)
{
    page_send(p, "</main></body></html>");
    if (p->failed) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(p->req, NULL);
}

// Jednoducha stranka s hlaskou (vysledek /save, /reconfig). text je konstanta.
static esp_err_t send_message_page(httpd_req_t *req, const char *text)
{
    page_t p;
    page_begin(&p, req, "AI-NOTER");
    page_send(&p, "<div class=card>");
    page_send(&p, text);
    page_send(&p, "</div>");
    return page_end(&p);
}

// ---------------- Nahravky (seznam + stazeni) ----------------

// Polozka seznamu. Limit jmena je stejny jako u /rec (portal_file_allowed: 63 B).
#define REC_NAME_MAX   63
#define REC_LIST_MAX   512   // strop poctu polozek na strance (512 * 80 B = 40 KB, PSRAM)

typedef struct {
    time_t   mtime;      // 0 = bez platneho casu
    uint64_t size;
    char     name[REC_NAME_MAX + 1];
} rec_item_t;

// Nejnovejsi prvni: polozky s platnym casem podle casu, bez casu az za nimi;
// pri shode podle jmena sestupne (vyssi index = novejsi). Uplne usporadani.
static int rec_item_cmp(const void *pa, const void *pb)
{
    const rec_item_t *a = pa;
    const rec_item_t *b = pb;
    if (a->mtime != b->mtime) {
        return (a->mtime > b->mtime) ? -1 : 1;
    }
    return strcasecmp(b->name, a->name);
}

// name "rec_0001.wav" + ext ".txt" -> existuje /sdcard/rec_0001.txt?
// base_out (cap > REC_NAME_MAX) dostane jmeno s novou priponou.
static bool sibling_exists(const char *name, const char *ext, char *base_out, size_t cap)
{
    strlcpy(base_out, name, cap);
    size_t l = strlen(base_out);
    if (l <= 4) {
        return false;
    }
    strcpy(base_out + l - 4, ext);
    char path[REC_NAME_MAX + 9];
    snprintf(path, sizeof(path), "/sdcard/%s", base_out);
    struct stat st;
    return stat(path, &st) == 0;
}

static void send_rec_item(page_t *p, const rec_item_t *it)
{
    char size[16];
    portal_fmt_size(it->size, size, sizeof(size));

    // Datum = cas zapisu souboru v casove zone zarizeni; jen kdyz byl platny.
    char date[40] = "";
    if (it->mtime != 0) {
        struct tm tm;
        if (localtime_r(&it->mtime, &tm) != NULL) {
            snprintf(date, sizeof(date), " &middot; %02d.%02d.%04d %02d:%02d",
                     tm.tm_mday % 100, (tm.tm_mon + 1) % 100,
                     (tm.tm_year + 1900) % 10000, tm.tm_hour % 100, tm.tm_min % 100);
        }
    }

    char sib[REC_NAME_MAX + 1];
    char line[320];
    // Jmeno proslo portal_file_allowed -> jen [A-Za-z0-9_.-], bezpecne do href i textu.
    snprintf(line, sizeof(line),
             "<li><span class=n><a href=\"/rec?f=%s\">%s</a><br>"
             "<span class=mut>%s &middot; %s%s</span></span>",
             it->name, it->name,
             portal_name_kind(it->name) == PORTAL_KIND_TASK ? "Ukol" : "Schuzka",
             size, date);
    page_send(p, line);
    if (sibling_exists(it->name, ".txt", sib, sizeof(sib))) {
        snprintf(line, sizeof(line),
                 "<a class=\"b ok\" href=\"/rec?f=%s\">Prepis</a></li>", sib);
        page_send(p, line);
    } else if (sibling_exists(it->name, ".err", sib, sizeof(sib))) {
        page_send(p, "<span class=\"b bad\">Prepis selhal</span></li>");
    } else {
        page_send(p, "<span class=\"b wait\">Ceka na prepis</span></li>");
    }
}

static esp_err_t recordings_get_handler(httpd_req_t *req)
{
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_t p;
    page_begin(&p, req, "Nahravky");
    page_send(&p, "<p><a href=/>&larr; Zpet</a></p>");

    // 1) Sber polozek (poradi adresare FAT neni poradi vzniku -> radi se v RAM).
    //    40 KB jde pres malloc do PSRAM (nad prah SPIRAM_MALLOC_ALWAYSINTERNAL).
    //    Projde se cely adresar; kdyz je polozek vic nez strop, drzi se nejnovejsi.
    rec_item_t *items = malloc(REC_LIST_MAX * sizeof(rec_item_t));
    int count = 0;
    bool more = false;
    DIR *d = (items != NULL) ? opendir("/sdcard") : NULL;
    if (d != NULL) {
        struct dirent *e;
        while (!p.failed && (e = readdir(d)) != NULL) {
            size_t L = strlen(e->d_name);
            // FAT kratke nazvy jsou velkymi pismeny (REC_0001.WAV) -> case-insensitive.
            // Jen jmena, ktera /rec opravdu vyda (a ktera jsou bezpecna do href).
            if (L <= 4 || L > REC_NAME_MAX || strcasecmp(e->d_name + L - 4, ".wav") != 0 ||
                !portal_file_allowed(e->d_name)) {
                continue;
            }
            rec_item_t it;
            memcpy(it.name, e->d_name, L + 1);
            it.mtime = 0;
            it.size = 0;
            // stat hned po readdir (FATFS VFS umi vyuzit prave nactenou polozku)
            char path[REC_NAME_MAX + 9];
            snprintf(path, sizeof(path), "/sdcard/%s", it.name);
            struct stat st;
            if (stat(path, &st) == 0) {
                if (!S_ISREG(st.st_mode)) {
                    continue;
                }
                // st_size je 32bit se znamenkem, FAT velikost bez znamenka (az 4 GB).
                it.size = (uint32_t)st.st_size;
                // Soubor zapsany bez platneho casu ma FAT 1980 -> bez data.
                time_t mt = st.st_mtime;
                struct tm tm;
                if (localtime_r(&mt, &tm) != NULL && tm.tm_year + 1900 >= 2024) {
                    it.mtime = mt;
                }
            }
            if (count < REC_LIST_MAX) {
                items[count++] = it;
                continue;
            }
            // Plno: nahrad nejstarsi drzenou polozku, je-li nova novejsi.
            more = true;
            int worst = 0;
            for (int i = 1; i < REC_LIST_MAX; i++) {
                if (rec_item_cmp(&items[i], &items[worst]) > 0) {
                    worst = i;
                }
            }
            if (rec_item_cmp(&it, &items[worst]) < 0) {
                items[worst] = it;
            }
        }
        closedir(d);
    }

    // 2) Vypis, nejnovejsi nahore.
    if (items == NULL) {
        page_send(&p, "<p class=mut>Malo pameti, zkuste to znovu.</p>");
    } else if (d == NULL) {
        page_send(&p, "<p class=mut>SD karta neni dostupna.</p>");
    } else if (count == 0) {
        page_send(&p, "<p class=mut>Zadne nahravky.</p>");
    } else {
        qsort(items, (size_t)count, sizeof(rec_item_t), rec_item_cmp);
        page_send(&p, "<ul class=l>");
        for (int i = 0; i < count && !p.failed; i++) {
            send_rec_item(&p, &items[i]);
        }
        page_send(&p, "</ul>");
        char tail[96];
        snprintf(tail, sizeof(tail), "<p class=mut>Celkem: %d%s</p>", count,
                 more ? " nejnovejsich (starsi se na stranku nevesly)" : "");
        page_send(&p, tail);
    }
    free(items);
    return page_end(&p);
}

static esp_err_t download_get_handler(httpd_req_t *req)
{
    if (!auth_ok(req)) {
        return send_401(req);
    }
    char q[128] = {0};
    char fname[64] = {0};
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "f", fname, sizeof(fname)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing f");
        return ESP_FAIL;
    }
    // Sanitizace - zadny path traversal (belt-and-suspenders vedle whitelistu nize).
    if (strchr(fname, '/') != NULL || strstr(fname, "..") != NULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
        return ESP_FAIL;
    }
    // Whitelist: jen nahravky/prepisy, ne config tajemstvi.
    if (!portal_file_allowed(fname)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
        return ESP_FAIL;
    }
    char path[96];
    snprintf(path, sizeof(path), "/sdcard/%s", fname);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
        return ESP_FAIL;
    }
    // .txt = prepis -> zobraz v prohlizeci; jinak stazeni.
    const char *ext = strrchr(fname, '.');
    if (ext != NULL && strcasecmp(ext, ".txt") == 0) {
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
    } else {
        httpd_resp_set_type(req, "application/octet-stream");
    }
    char *buf = malloc(4096);
    if (buf != NULL) {
        size_t r;
        while ((r = fread(buf, 1, 4096, f)) > 0) {
            if (httpd_resp_send_chunk(req, buf, r) != ESP_OK) {
                break;
            }
        }
        free(buf);
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

// Root: naskenuje okolni WiFi a nabidne SSID jako seznam (datalist) - uzivatel
// vybere nebo dopise skryte SSID a zada jen heslo.
static esp_err_t root_get_handler(httpd_req_t *req)
{
    page_t p;

    // Pripojeno k WiFi (STA) -> home page (pod zamkem).
    if (s_state != SVC_WIFI_PROVISIONING) {
        if (!auth_ok(req)) {
            return send_401(req);
        }
        char ip[16] = "?";
        svc_wifi_get_ip(ip, sizeof(ip));
        page_begin(&p, req, "AI-NOTER");
        page_send(&p, "<div class=card>Pripojeno k WiFi<br><span class=mut>IP: ");
        page_send(&p, ip);
        page_send(&p,
            "</span><br><a class=btn href=/recordings>Nahravky a prepisy</a></div>"
            // Potvrzeni bez JS: tlacitko je az v rozbalenem <details>.
            "<details class=card><summary>Zmenit WiFi</summary>"
            "<p class=mut>Smaze ulozenou sit a restartuje zarizeni do rezimu "
            "nastaveni.</p><form method=POST action=/reconfig>"
            "<button class=sec>Smazat WiFi a restartovat</button></form></details>");
        return page_end(&p);
    }

    // Provisioning (AP) -> scan okolnich siti + setup formular.
    page_begin(&p, req, "AI-NOTER WiFi");
    page_send(&p,
        "<form class=card method=POST action=/save>"
        "<label for=ss>Sit (vyber ze seznamu nebo napis)</label>"
        "<input id=ss name=ssid autocomplete=off autocapitalize=none "
        "autocorrect=off spellcheck=false>");
    // Sit se vybira klepnutim na tlacitko (datalist iOS Safari nenabidl).
    // SSID je v data atributu (HTML-escapovane), do JS se nevklada.
    int shown = 0;

    // Blokujici scan; AP zustava (jsme v APSTA rezimu).
    wifi_scan_config_t scan_cfg = {0};
    if (esp_wifi_scan_start(&scan_cfg, true) == ESP_OK) {
        uint16_t num = 0;
        esp_wifi_scan_get_ap_num(&num);
        if (num > 20) {
            num = 20;
        }
        wifi_ap_record_t recs[20];
        if (esp_wifi_scan_get_ap_records(&num, recs) == ESP_OK) {
            for (int i = 0; i < num; i++) {
                if (recs[i].ssid[0] == '\0') {
                    continue;
                }
                // ssid[33] nemusi byt ukoncene NUL pri 32 B SSID -> kopie s NUL.
                char ssid[33];
                memcpy(ssid, recs[i].ssid, 32);
                ssid[32] = '\0';
                bool dup = false;   // stejne SSID z vice AP jen jednou
                for (int j = 0; j < i && !dup; j++) {
                    dup = memcmp(recs[j].ssid, recs[i].ssid, 32) == 0;
                }
                if (dup) {
                    continue;
                }
                page_send(&p, "<button type=button class=net data-s=\"");
                page_send_esc(&p, ssid);
                page_send(&p, "\" onclick=\"var s=document.getElementById('ss');"
                              "s.value=this.dataset.s;"
                              "document.getElementById('pw').focus()\">");
                page_send_esc(&p, ssid);
                page_send(&p, "</button>");
                shown++;
            }
        }
    }

    if (shown == 0) {
        page_send(&p, "<p class=mut>Zadna sit nenalezena - napis nazev rucne nebo "
                      "nacti stranku znovu.</p>");
    }
    page_send(&p,
        "<label for=pw>Heslo</label>"
        "<input id=pw name=pass type=password autocomplete=off autocapitalize=none>"
        "<label class=c><input type=checkbox "
        "onclick=\"document.getElementById('pw').type=this.checked?'text':'password'\">"
        " Zobrazit heslo</label>"
        "<button>Ulozit</button></form>");
    return page_end(&p);
}

static void restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t save_post_handler(httpd_req_t *req)
{
    // Jen v rezimu nastaveni (AP). V STA rezimu by jinak kdokoli v LAN mohl
    // bez hesla prepsat ulozenou sit a restartovat zarizeni.
    if (s_state != SVC_WIFI_PROVISIONING) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "not in setup mode");
        return ESP_FAIL;
    }
    // 640 B: SSID(32) + heslo(64) po URL-encode (%xx = 3 B/znak) se do 255 nevejde.
    char buf[640];
    int total = req->content_len;
    if (total >= (int)sizeof(buf)) {
        // Delsi telo by se parsovalo jen zcasti (pole za hranici by vypadalo jako
        // chybejici). Platny formular se sem vejde vzdy.
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long");
        return ESP_FAIL;
    }
    int cap = (total < (int)sizeof(buf) - 1) ? total : (int)sizeof(buf) - 1;
    int received = 0;
    while (received < cap) {
        int r = httpd_req_recv(req, buf + received, cap - received);
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    buf[received] = '\0';

    // Dopij zbytek tela (kdyby bylo delsi nez buffer), at nezustane v socketu
    // a nerozbije parsovani dalsiho requestu tehoz klienta.
    int remaining = total - received;
    char sink[128];
    while (remaining > 0) {
        int chunk = (remaining < (int)sizeof(sink)) ? remaining : (int)sizeof(sink);
        int r = httpd_req_recv(req, sink, chunk);
        if (r <= 0) {
            break;
        }
        remaining -= r;
    }

    // Buffery na URL-encoded hodnotu (az 3 B/znak); delka se hlida az po dekodovani.
    // Useknuta nebo prilis dlouha hodnota = chyba (ne tiche ulozeni prazdneho hesla).
    char ssid[32 * 3 + 1] = {0};
    char pass[64 * 3 + 1] = {0};
    esp_err_t e_ssid = httpd_query_key_value(buf, "ssid", ssid, sizeof(ssid));
    esp_err_t e_pass = httpd_query_key_value(buf, "pass", pass, sizeof(pass));
    bool dec_ok = urldecode(ssid);
    dec_ok = urldecode(pass) && dec_ok;

    if (!dec_ok) {
        return send_message_page(req, "Neplatny znak v SSID nebo hesle. <a href=/>Zpet</a>");
    }
    if (e_ssid != ESP_OK || strlen(ssid) == 0) {
        return send_message_page(req, "SSID chybi nebo je prilis dlouhe. <a href=/>Zpet</a>");
    }
    if ((e_pass != ESP_OK && e_pass != ESP_ERR_NOT_FOUND) ||
        strlen(ssid) > 32 || strlen(pass) > 64) {
        return send_message_page(req, "SSID nebo heslo je prilis dlouhe. <a href=/>Zpet</a>");
    }
    // 64 znaku = WPA klic zapsany hexadecimalne (driver jinou 64znakovou hodnotu neprijme).
    if (strlen(pass) == 64 && strspn(pass, "0123456789abcdefABCDEF") != 64) {
        return send_message_page(req, "Heslo muze mit nejvys 63 znaku "
                                      "(64 jen jako hexadecimalni klic). <a href=/>Zpet</a>");
    }

    esp_err_t err = creds_save(ssid, pass);
    if (err != ESP_OK) {
        // Neresetuj - jinak by uzivatel skoncil v nekonecne provisioning smycce.
        ESP_LOGE(TAG, "creds_save failed: %s", esp_err_to_name(err));
        return send_message_page(req, "Chyba ulozeni (NVS). <a href=/>Zkuste znovu</a>.");
    }
    ESP_LOGI(TAG, "credentials saved for '%s', restarting", ssid);
    // Restart se planuje i kdyz odeslani stranky selze (credentials uz jsou ulozene).
    esp_err_t sent = send_message_page(req, "Ulozeno. Zarizeni se restartuje...");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return sent;
}

// Home page "Zmenit WiFi" -> smaz credentials a restartuj (nabootuje do portalu).
static esp_err_t reconfig_post_handler(httpd_req_t *req)
{
    if (!auth_ok(req)) {
        return send_401(req);
    }
    svc_wifi_clear_credentials();
    ESP_LOGI(TAG, "reconfig requested, clearing WiFi + restart");
    esp_err_t sent = send_message_page(req, "WiFi vymazana. Zarizeni se restartuje do rezimu nastaveni...");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return sent;
}

// ---------------- Captive portal (jen rezim nastaveni) ----------------

// Neznama adresa v rezimu nastaveni = test pripojeni telefonu/pocitace
// (captive.apple.com/hotspot-detect.html, /generate_204...). Presmerovani na
// portal jim rekne "tady je prihlasovaci stranka" a system ji sam otevre.
static esp_err_t captive_404_handler(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (s_state != SVC_WIFI_PROVISIONING) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, "Otevri http://192.168.4.1/", HTTPD_RESP_USE_STRLEN);
}

// DNS na AP: na kazdy dotaz A odpovi adresou zarizeni (klienti dostanou AP
// jako DNS server z DHCP). Bezi jen v rezimu nastaveni; ten konci restartem,
// takze task nema ukonceni.
static void captive_dns_task(void *arg)
{
    (void)arg;
    static const uint8_t ip[4] = { 192, 168, 4, 1 };
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "captive dns: socket/bind selhal");
        if (sock >= 0) {
            close(sock);
        }
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive dns bezi");
    static uint8_t q[256];
    static uint8_t r[272];
    for (;;) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = recvfrom(sock, q, sizeof(q), 0, (struct sockaddr *)&from, &flen);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        int rn = portal_dns_reply(q, (size_t)n, ip, r, sizeof(r));
        if (rn > 0) {
            sendto(sock, r, (size_t)rn, 0, (struct sockaddr *)&from, flen);
        }
    }
}

static void start_httpd(void)
{
    if (s_httpd != NULL) {   // idempotentni - bezi v STA i portal rezimu
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;   // root handler ma na stacku ~1,6 kB scan bufferu
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }
    httpd_uri_t root     = { .uri = "/",           .method = HTTP_GET,  .handler = root_get_handler };
    httpd_uri_t save     = { .uri = "/save",       .method = HTTP_POST, .handler = save_post_handler };
    httpd_uri_t reconfig = { .uri = "/reconfig",   .method = HTTP_POST, .handler = reconfig_post_handler };
    httpd_uri_t recs     = { .uri = "/recordings", .method = HTTP_GET,  .handler = recordings_get_handler };
    httpd_uri_t rec      = { .uri = "/rec",        .method = HTTP_GET,  .handler = download_get_handler };
    httpd_register_uri_handler(s_httpd, &root);
    httpd_register_uri_handler(s_httpd, &save);
    httpd_register_uri_handler(s_httpd, &reconfig);
    httpd_register_uri_handler(s_httpd, &recs);
    httpd_register_uri_handler(s_httpd, &rec);
}

// Po uspesnem STA pripojeni: nacti web config z SD a spust web (pokud zapnuty).
// Bezi v kontextu svc_wifi_start (dost stacku na SD I/O + mbedtls).
static void start_web_if_enabled(void)
{
    web_load_cfg();
    if (s_web_enabled) {
        start_httpd();
    } else {
        ESP_LOGI(TAG, "web portal disabled (device.txt web_portal=off)");
    }
}

esp_err_t svc_wifi_start_portal(void)
{
    s_state = SVC_WIFI_PROVISIONING;
    esp_wifi_stop();
    s_started = false;

    // Vynuluj STA config, at se driver nesnazi na pozadi pripojovat ke stare
    // (nefunkcni) siti - to by rozbilo scan a shazovalo klienty z AP.
    wifi_config_t empty = {0};
    esp_wifi_set_config(WIFI_IF_STA, &empty);

    wifi_config_t ap = {0};
    strncpy((char *)ap.ap.ssid, SVC_WIFI_AP_SSID, sizeof(ap.ap.ssid) - 1);
    strncpy((char *)ap.ap.password, SVC_WIFI_AP_PASS, sizeof(ap.ap.password) - 1);
    ap.ap.ssid_len       = strlen(SVC_WIFI_AP_SSID);
    ap.ap.channel        = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode       = WIFI_AUTH_WPA2_PSK;

    // APSTA: AP pro portal + STA aktivni kvuli skenovani okolnich siti.
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;

    start_httpd();
    if (s_httpd != NULL) {
        httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, captive_404_handler);
    }
    static bool s_dns_started = false;
    if (!s_dns_started) {
        s_dns_started = xTaskCreate(captive_dns_task, "captive_dns", 3072, NULL, 4, NULL) == pdPASS;
    }
    ESP_LOGI(TAG, "provisioning portal: connect to '%s' (heslo %s), open http://192.168.4.1",
             SVC_WIFI_AP_SSID, SVC_WIFI_AP_PASS);
    return ESP_OK;
}

esp_err_t svc_wifi_start(void)
{
    char ssid[33] = {0};
    char pass[65] = {0};

    // Priorita: 1) /sdcard/wifi.txt  2) NVS  3) vychozi SSID  4) SoftAP portal.
    // 1) Konfiguracni soubor na SD (rucni override / prvni nastaveni)
    if (creds_from_file(ssid, sizeof(ssid), pass, sizeof(pass)) == ESP_OK) {
        ESP_LOGI(TAG, "using credentials from %s", SVC_WIFI_CONFIG_FILE);
        if (connect_sta(ssid, pass) == ESP_OK) {
            creds_save(ssid, pass);   // zapamatuj do NVS
            start_web_if_enabled();
            return ESP_OK;
        }
    }

    // 2) Ulozene v NVS (portal / predchozi nastaveni)
    if (creds_load(ssid, sizeof(ssid), pass, sizeof(pass)) == ESP_OK && ssid[0] != '\0') {
        if (connect_sta(ssid, pass) == ESP_OK) {
            start_web_if_enabled();
            return ESP_OK;
        }
    }

    // 3) Vychozi SSID (uzivatel vytvori hotspot dle manualu)
    ESP_LOGI(TAG, "trying default SSID '%s'", SVC_WIFI_DEFAULT_SSID);
    if (connect_sta(SVC_WIFI_DEFAULT_SSID, SVC_WIFI_DEFAULT_PASS) == ESP_OK) {
        creds_save(SVC_WIFI_DEFAULT_SSID, SVC_WIFI_DEFAULT_PASS);
        start_web_if_enabled();
        return ESP_OK;
    }

    // 4) SoftAP provisioning portal
    ESP_LOGW(TAG, "no connection, starting provisioning portal");
    return svc_wifi_start_portal();
}

bool svc_wifi_is_connected(void)
{
    return s_state == SVC_WIFI_CONNECTED;
}

esp_err_t svc_wifi_reconnect(void)
{
    // Vynuceny reconnect po vypadku (napr. z tlacitka/menu - budouci battery
    // optimalizace). Nedava smysl v portal rezimu ani pred prvnim connectem.
    if (s_state == SVC_WIFI_PROVISIONING) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;   // driver jeste nebezi
    }
    if (s_state == SVC_WIFI_CONNECTING) {
        return ESP_ERR_INVALID_STATE;   // uz probiha (re)connect - nezasahovat
    }
    ESP_LOGI(TAG, "vynuceny reconnect");
    s_state = SVC_WIFI_CONNECTING;
    s_reconnecting = true;
    s_retry = 0;
    xEventGroupClearBits(s_events, BIT_CONNECTED | BIT_FAILED);
    return esp_wifi_connect();
}

esp_err_t svc_wifi_set_high_throughput(bool on)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;   // driver jeste nebezi
    }
    esp_err_t r = esp_wifi_set_ps(on ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_set_ps(%d) failed: %s", on, esp_err_to_name(r));
    }
    return r;
}

svc_wifi_state_t svc_wifi_state(void)
{
    return s_state;
}

esp_err_t svc_wifi_get_ip(char *buf, size_t len)
{
    if (buf == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const char *ifkey = (s_state == SVC_WIFI_PROVISIONING) ? "WIFI_AP_DEF" : "WIFI_STA_DEF";
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey(ifkey);
    esp_netif_ip_info_t ip;
    if (netif == NULL || esp_netif_get_ip_info(netif, &ip) != ESP_OK) {
        return ESP_FAIL;
    }
    snprintf(buf, len, IPSTR, IP2STR(&ip.ip));
    return ESP_OK;
}

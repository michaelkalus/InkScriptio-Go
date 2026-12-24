#include "svc_wifi.h"
#include "svc_store.h"
#include "portal_html.h"
#include "devcfg.h"
#include "dev_limits.h"
#include "formenc.h"
#include "devpass.h"
#include "server_form.h"
#include "fs_replace.h"

#include <string.h>
#include <errno.h>
#include <strings.h>   // strcasecmp, strncasecmp
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include "mbedtls/base64.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "nvs.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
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
static volatile bool s_netif_ready;   // esp_netif + STA/AP rozhrani existuji (nastavi svc_wifi_init)
static httpd_handle_t s_httpd = NULL;
static int s_retry = 0;
static bool s_started = false;   // esp_wifi_start() uz probehl
static bool s_reconnecting = false;  // true = retryujeme ztracene NAVAZANE spojeni
                                     // (jina cap + NEpadat do portalu, viz handler)

// Web portal (STA rezim): zap/vyp + heslo (Basic Auth) z /sdcard/device.txt.
static bool s_web_enabled = true;
static bool s_web_cfg_bad = false;  // device.txt se nepodarilo precist cely -> STA portal nespoustet
static bool s_web_locked = false;   // main: nastaveni neni duveryhodne -> STA portal nespoustet
static char s_web_pass[DEVCFG_PASS_MAX + 1];   // ucinne heslo portalu (vlastni, jinak heslo zarizeni)
static bool s_web_custom = false;   // true = plati vlastni heslo z device.txt
// Heslo zarizeni (nahodne, pro kazdy kus jine): heslo site nastaveni (SoftAP) a
// vychozi heslo portalu. Vznikne jednou pri bootu (svc_wifi_device_pass_init),
// pak se uz nemeni -> ctenari z jinych tasku nepotrebuji zamek. NIKDY nelogovat.
static char s_dev_pass[DEVPASS_LEN + 1];
#define NVS_NS_DEV     "devid"       // mimo "wificfg": Smazat WiFi ho nesmi smazat
#define NVS_KEY_DEVPW  "portal_pw"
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
    err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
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
    s_netif_ready = true;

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

// Zdroj bajtu pro heslo: SHA-256(seed || citac). Seed je nasbirany z HW RNG po
// dobu DEV_SEED_ROUNDS * DEV_SEED_GAP_MS se zapnutym vnitrnim zdrojem entropie
// (doporuceni ESP-IDF: softwarovy generator nad seedem z HW RNG). Sber v case
// misto jednoho cteni: heslo nestoji na jedinem okamziku stavu RNG.
#define DEV_SEED_ROUNDS  32
#define DEV_SEED_GAP_MS  2
typedef struct {
    uint8_t  seed[DEV_SEED_ROUNDS * 8];
    uint32_t counter;
} dev_rnd_t;

static bool rnd_seeded(void *buf, size_t n, void *ctx)
{
    dev_rnd_t *r = ctx;
    uint8_t *out = buf;
    while (n > 0) {
        uint8_t in[sizeof(r->seed) + sizeof(r->counter)];
        uint8_t h[32];
        memcpy(in, r->seed, sizeof(r->seed));
        memcpy(in + sizeof(r->seed), &r->counter, sizeof(r->counter));
        r->counter++;
        if (mbedtls_sha256(in, sizeof(in), h, 0) != 0) {
            return false;
        }
        size_t k = n < sizeof(h) ? n : sizeof(h);
        memcpy(out, h, k);
        out += k;
        n -= k;
    }
    return true;
}

// Ulozene heslo zarizeni: prevezme se jen cela platna hodnota (zadny zkraceny
// ani poskozeny zaznam).
static bool dev_pass_load(char *out)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_DEV, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    char tmp[DEVPASS_LEN + 1] = {0};
    size_t len = sizeof(tmp);
    esp_err_t err = nvs_get_str(h, NVS_KEY_DEVPW, tmp, &len);
    nvs_close(h);
    if (err != ESP_OK || len != sizeof(tmp) || !devpass_valid(tmp)) {
        return false;
    }
    memcpy(out, tmp, sizeof(tmp));
    return true;
}

void svc_wifi_device_pass_init(void)
{
    if (s_dev_pass[0] != '\0') {
        return;   // uz zname (i kdyz se ho nepodarilo ulozit) - behem behu se nemeni
    }
    char pw[DEVPASS_LEN + 1];
    if (dev_pass_load(pw)) {
        memcpy(s_dev_pass, pw, sizeof(pw));
        return;
    }
    // Prvni spusteni (nebo smazana NVS). Heslo vznika JEN tady, pri bootu pred
    // WiFi/ADC/I2S, kde smi bezet vnitrni zdroj entropie; pozdeji uz nikdy.
    static dev_rnd_t r;   // 260 B mimo stack app_main
    memset(&r, 0, sizeof(r));
    bootloader_random_enable();
    for (int i = 0; i < DEV_SEED_ROUNDS; i++) {
        esp_fill_random(r.seed + i * 8, 8);
        vTaskDelay(pdMS_TO_TICKS(DEV_SEED_GAP_MS));
    }
    bootloader_random_disable();
    bool ok = devpass_generate(rnd_seeded, &r, pw);
    memset(&r, 0, sizeof(r));
    if (!ok) {
        ESP_LOGE(TAG, "heslo zarizeni se nepodarilo vygenerovat - sit nastaveni a portal bez vlastniho hesla zustanou vypnute");
        return;
    }
    memcpy(s_dev_pass, pw, sizeof(pw));
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS_DEV, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_str(h, NVS_KEY_DEVPW, s_dev_pass);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        // Heslo plati do restartu (je videt na displeji), pak vznikne nove.
        ESP_LOGE(TAG, "heslo zarizeni nejde ulozit (%s) - plati jen do restartu", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "vygenerovano nove heslo zarizeni (viz displej: MENU > Portal)");
    }
}

static void web_build_auth(void)
{
    s_expected_auth[0] = '\0';   // prazdne = neprihlasi se nikdo (viz auth_ok)
    if (s_web_pass[0] == '\0') {
        return;                  // bez hesla nikdy nevznikne platne "admin:"
    }
    char cred[80];
    int n = snprintf(cred, sizeof(cred), "admin:%s", s_web_pass);
    unsigned char b64[128];
    size_t olen = 0;
    if (mbedtls_base64_encode(b64, sizeof(b64), &olen,
                              (const unsigned char *)cred, n) == 0) {
        snprintf(s_expected_auth, sizeof(s_expected_auth), "Basic %.*s", (int)olen, b64);
    }
}

// Nacte web_portal (on/off) a web_pass z /sdcard/device.txt. Pravidla vyberu
// hesla jsou v devcfg_web_feed (host test). Bez platneho web_pass plati heslo
// zarizeni. KONVENCE: heslo je tajemstvi -> NIKDY nelogovat plaintextem.
static void web_load_cfg(void)
{
    devcfg_web_t w;
    devcfg_web_begin(&w);
    bool bad = false;
    errno = 0;
    FILE *f = fopen("/sdcard/device.txt", "r");
    if (f != NULL) {
        char buf[128];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            devcfg_web_feed(&w, buf, n);
        }
        bad = ferror(f) != 0;
        fclose(f);
        devcfg_web_end(&w);
    } else if (errno != ENOENT) {
        bad = true;
    }
    // Soubor, ktery nejde precist cely, muze skryvat web_portal=off nebo vlastni
    // heslo -> STA portal se nespusti (chybejici soubor je v poradku: vychozi).
    s_web_cfg_bad = bad;
    if (bad) {
        ESP_LOGE(TAG, "device.txt nejde precist cely - web portal zustane zavreny");
        devcfg_web_begin(&w);
    }
    s_web_enabled = !w.portal_off;
    s_web_custom = w.has_pass;
    strlcpy(s_web_pass, w.has_pass ? w.pass : s_dev_pass, sizeof(s_web_pass));
    web_build_auth();
}

// Pouzivani portalu oddaluje automaticke uspani.
static volatile uint32_t s_last_use_s = 0;

static void portal_used(void)
{
    s_last_use_s = (uint32_t)(esp_timer_get_time() / 1000000);
}

uint32_t svc_wifi_portal_last_use_s(void)
{
    return s_last_use_s;
}

// V provisioning (AP) rezimu bez hesla (prvni setup). V STA vse pod zamkem.
static bool auth_ok(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        portal_used();
        return true;
    }
    char hdr[128];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK) {
        return false;
    }
    bool ok = s_expected_auth[0] != '\0' && strcmp(hdr, s_expected_auth) == 0;
    if (ok) {
        portal_used();
    }
    return ok;
}

static esp_err_t send_401(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"InkScriptio Go\"");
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
        "<meta name=color-scheme content=light><title>");
    page_send(p, title);
    page_send(p, "</title><style>");
    page_send(p, portal_html_css);
    page_send(p, "</style></head><body><main><h1>");
    page_send(p, title);
    page_send(p, "</h1>");
}

static esp_err_t page_end(page_t *p)
{
    // Odkaz na verejne repo InkScriptio (repo firmwaru je soukrome).
    page_send(p, "<footer class=mut>InkScriptio Go ");
    page_send(p, esp_app_get_description()->version);
    page_send(p, " &middot; <a href=\"https://github.com/michaelkalus/InkScriptio\">GitHub</a>"
                 "</footer></main></body></html>");
    if (p->failed) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(p->req, NULL);
}

// Jednoducha stranka s hlaskou (vysledek /save, /reconfig). text je konstanta.
static esp_err_t send_message_page(httpd_req_t *req, const char *text)
{
    page_t p;
    page_begin(&p, req, "InkScriptio Go");
    page_send(&p, "<div class=card>");
    page_send(&p, text);
    page_send(&p, "</div>");
    return page_end(&p);
}

// ---------------- Nahravky (seznam + stazeni) ----------------

// .err s class=duplicate neni chyba: nahravku uz server ma a prepis je na webu.
// Cte se jen zacatek souboru (class je vzdy prvni radek, viz err_state_serialize
// v svc_jobs; primo volat nejde - svc_jobs zavisi na svc_wifi).
static bool err_is_duplicate(const char *errpath)
{
    static const char want[] = "class=duplicate\n";
    char head[sizeof(want)] = {0};
    FILE *f = fopen(errpath, "r");
    if (f == NULL) {
        return false;
    }
    size_t n = fread(head, 1, sizeof(want) - 1, f);
    fclose(f);
    return n == sizeof(want) - 1 && strcmp(head, want) == 0;
}

// Polozka seznamu.
#define REC_NAME_MAX   23    // jako store_ent_t.name
#define REC_LIST_MAX   512   // strop poctu polozek na strance (512 * 40 B = 20 KB, PSRAM)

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

    char line[320];
    // Jmeno proslo store_name_parse -> jen [A-Za-z0-9_.], bezpecne do href i textu.
    snprintf(line, sizeof(line),
             "<li><span class=n><a href=\"/rec?f=%s\">%s</a><br>"
             "<span class=mut>%s &middot; %s%s</span></span>",
             it->name, it->name,
             portal_name_kind(it->name) == PORTAL_KIND_TASK ? "Ukol" : "Schuzka",
             size, date);
    page_send(p, line);
    char errpath[STORE_PATH_MAX];
    char txt[8] = "";
    bool has_txt = svc_store_sibling_state(it->name, STORE_TXT) == STORE_PRESENT;
    store_inf_status_t inf = has_txt ? STORE_INF_OK
                                     : svc_store_inf_get(it->name, "txt", txt, sizeof(txt));
    if (has_txt) {
        snprintf(line, sizeof(line),
                 "<a class=\"b ok\" href=\"/rec?f=%.*s.txt\">Prepis</a></li>",
                 (int)strcspn(it->name, "."), it->name);
        page_send(p, line);
    } else if (inf == STORE_INF_BAD || (inf == STORE_INF_OK && strcmp(txt, "off") == 0)) {
        // Stejne poradi jako job_ui_state (svc_jobs zavisi na svc_wifi, volat nejde).
        page_send(p, "<span class=\"b mut\">Bez prepisu</span></li>");
    } else if (svc_store_sibling_path(it->name, STORE_ERR, errpath, sizeof(errpath)) &&
               svc_store_state(errpath) == STORE_PRESENT) {
        if (err_is_duplicate(errpath)) {
            page_send(p, "<span class=\"b ok\">Prepis je na webu</span></li>");
        } else {
            page_send(p, "<span class=\"b bad\">Prepis selhal</span></li>");
        }
    } else {
        page_send(p, "<span class=\"b wait\">Ceka na prepis</span></li>");
    }
}

typedef struct {
    rec_item_t *items;
    int         count;
    bool        more;    // nevesly se vsechny
} rec_ctx_t;

static bool rec_collect_cb(const store_ent_t *e, void *ctx)
{
    rec_ctx_t *c = ctx;
    rec_item_t it = { .mtime = e->mtime, .size = e->size };
    strlcpy(it.name, e->name, sizeof(it.name));
    if (c->count < REC_LIST_MAX) {
        c->items[c->count++] = it;
        return true;
    }
    // Plno: nahrad nejstarsi drzenou polozku, je-li nova novejsi.
    c->more = true;
    int worst = 0;
    for (int i = 1; i < REC_LIST_MAX; i++) {
        if (rec_item_cmp(&c->items[i], &c->items[worst]) > 0) {
            worst = i;
        }
    }
    if (rec_item_cmp(&it, &c->items[worst]) < 0) {
        c->items[worst] = it;
    }
    return true;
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
    //    20 KB jde pres malloc do PSRAM (nad prah SPIRAM_MALLOC_ALWAYSINTERNAL).
    //    Projde se cely adresar; kdyz je polozek vic nez strop, drzi se nejnovejsi.
    rec_item_t *items = malloc(REC_LIST_MAX * sizeof(rec_item_t));
    rec_ctx_t c = { .items = items };
    bool read_ok = (items != NULL) && svc_store_scan(STORE_WAV, rec_collect_cb, &c);
    int count = c.count;

    int root = svc_store_root_files();
    if (root > 0) {
        char note[200];
        snprintf(note, sizeof(note),
                 "<p class=card>V koreni karty je %d starsich souboru. Presunte je v "
                 "pocitaci skriptem sd-presun.sh.</p>", root);
        page_send(&p, note);
    }

    // 2) Vypis, nejnovejsi nahore.
    if (items == NULL) {
        page_send(&p, "<p class=mut>Malo pameti, zkuste to znovu.</p>");
    } else if (!read_ok) {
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
                 c.more ? " nejnovejsich (starsi se na stranku nevesly)" : "");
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
    char path[STORE_PATH_MAX];
    if (!portal_file_allowed(fname) || !svc_store_file_path(fname, path, sizeof(path))) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
        return ESP_FAIL;
    }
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
            portal_used();   // dlouhe stahovani
        }
        free(buf);
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

// Formular vyberu WiFi: naskenuje okolni site a nabidne je jako tlacitka.
// Pouziva ho rezim nastaveni (AP) i stranka /wifi v beznem rezimu.
static void send_wifi_form(page_t *p)
{
    page_send(p,
        "<form class=card method=POST action=/save>"
        "<h2>1. Vyber sit</h2>"
        "<p id=ld class=mut>Hledam okolni site, chvilku strpeni...</p>");
    // Sit se vybira klepnutim na tlacitko (datalist iOS Safari nenabidl).
    // SSID je v data atributu (HTML-escapovane), do JS se nevklada.
    int shown = 0;

    // Sken v beznem rezimu odladi radio z kanalu AP - uz odeslany zacatek
    // stranky (s hlaskou "Hledam...") by jinak dorazil az po skenu.
    vTaskDelay(pdMS_TO_TICKS(300));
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
                page_send(p, "<button type=button class=net data-s=\"");
                page_send_esc(p, ssid);
                page_send(p, "\" onclick=\"pk(this)\">");
                page_send_esc(p, ssid);
                page_send(p, "</button>");
                shown++;
            }
        }
    }

    page_send(p, "<style>#ld{display:none}</style>");   // hledani skoncilo
    if (shown == 0) {
        page_send(p, "<p class=mut>Zadna sit nenalezena - nacti stranku znovu nebo "
                      "napis nazev site rucne nize.</p>");
    } else {
        page_send(p, "<p class=mut>Sit v seznamu neni? Napis jeji nazev rucne nize.</p>");
    }
    page_send(p,
        // pk: oznaci vybranou sit, vyplni nazev a skoci na heslo. Rucni psani
        // nazvu oznaceni zrusi (un).
        "<script>function un(){document.querySelectorAll('.net.on').forEach("
        "function(b){b.classList.remove('on')})}"
        "function pk(b){un();b.classList.add('on');"
        "document.getElementById('ss').value=b.dataset.s;"
        "document.getElementById('pw').focus()}</script>"
        "<h2>2. Prihlaseni</h2>"
        "<label for=ss>Nazev site</label>"
        "<input id=ss name=ssid autocomplete=off autocapitalize=none "
        "autocorrect=off spellcheck=false oninput=un()>"
        "<label for=pw>Heslo</label>"
        "<input id=pw name=pass type=password autocomplete=off autocapitalize=none>"
        "<label class=c><input type=checkbox "
        "onclick=\"document.getElementById('pw').type=this.checked?'text':'password'\">"
        " Zobrazit heslo</label>"
        "<button>Ulozit a pripojit</button></form>");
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
        page_begin(&p, req, "InkScriptio Go");
        page_send(&p, "<div class=card>Pripojeno k WiFi<br><span class=mut>IP: ");
        page_send(&p, ip);
        page_send(&p,
            "</span><br><a class=btn href=/recordings>Nahravky a prepisy</a> "
            "<a class='btn q' href=/server>Server</a> "
            "<a class='btn q' href=/settings>Nastaveni</a> "
            "<a class='btn q' href=/wifi>Zmenit WiFi</a></div>");
        struct stat st;
        if (stat("/sdcard/server.txt", &st) != 0 && errno == ENOENT) {
            page_send(&p, "<div class=card>Jeste nastavte server pro prepis. "
                          "<a href=/server>Nastavit server</a></div>");
        }
        return page_end(&p);
    }

    // Provisioning (AP) -> scan okolnich siti + setup formular.
    page_begin(&p, req, "InkScriptio Go - WiFi");
    send_wifi_form(&p);
    return page_end(&p);
}

static void restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

// ---------------- Restart po zmene nastaveni ----------------

// Brana restartu (registruje main): acquire zarezervuje restart - zakaze novou
// nahravku i uspani a pocka na klid workeru; false = zarizeni je zaneprazdnene
// a nic se nezmenilo. release rezervaci vrati (zmena se nakonec nekonala).
static bool (*s_gate_acquire)(void) = NULL;
static void (*s_gate_release)(void) = NULL;

void svc_wifi_portal_info(svc_wifi_portal_info_t *out)
{
    memset(out, 0, sizeof(*out));
    svc_wifi_state_t st = s_state;
    if (st == SVC_WIFI_PROVISIONING) {
        out->mode = SVC_WIFI_PORTAL_SETUP;
        strlcpy(out->ip, "192.168.4.1", sizeof(out->ip));
        strlcpy(out->pass, s_dev_pass, sizeof(out->pass));
        return;
    }
    if (st != SVC_WIFI_CONNECTED) {
        out->mode = SVC_WIFI_PORTAL_NO_NET;
        return;
    }
    if (s_web_locked || s_web_cfg_bad) {
        out->mode = SVC_WIFI_PORTAL_LOCKED;
    } else if (!s_web_enabled) {
        out->mode = SVC_WIFI_PORTAL_OFF;
    } else if (s_httpd == NULL || svc_wifi_get_ip(out->ip, sizeof(out->ip)) != ESP_OK) {
        out->mode = SVC_WIFI_PORTAL_NO_NET;   // pripojeno, portal jeste nebezi
        out->ip[0] = '\0';
    } else {
        out->mode = SVC_WIFI_PORTAL_RUNNING;
        out->custom = s_web_custom;
        if (!s_web_custom) {
            strlcpy(out->pass, s_dev_pass, sizeof(out->pass));
        }
    }
}

void svc_wifi_set_web_locked(bool locked)
{
    s_web_locked = locked;
}

void svc_wifi_set_restart_gate(bool (*acquire)(void), void (*release)(void))
{
    s_gate_acquire = acquire;
    s_gate_release = release;
}

static bool gate_acquire(void)
{
    return (s_gate_acquire == NULL) || s_gate_acquire();
}

static void gate_release(void)
{
    if (s_gate_release != NULL) {
        s_gate_release();
    }
}

// Volat az po uspesne zmene trvaleho stavu (rezervace brany se drzi do restartu).
static void schedule_restart(void)
{
    if (xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL) != pdPASS) {
        // Bez tasku: restartuj primo (jinak by bezel stary stav s novym configem).
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
    }
}

// Zmenove pozadavky v STA rezimu jen z vlastnich stranek portalu: Host musi byt
// IP zarizeni (ne cizi jmeno smerovane na nasi IP) a Origin - nebo pri jeho
// absenci Referer - musi byt http://<IP>. Bez dukazu puvodu se odmita.
// POZOR: volat PRED prvnim odeslanym kusem odpovedi (pak uz hlavicky nejsou).
// Hlavicka do bufferu; NOT_FOUND kdyz chybi, FAIL kdyz se cela nevejde
// (httpd_req_get_hdr_value_str hlasi useknuti az od delky > cap).
static esp_err_t hdr_get(httpd_req_t *req, const char *name, char *buf, size_t cap)
{
    size_t l = httpd_req_get_hdr_value_len(req, name);
    if (l == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (l >= cap) {
        return ESP_FAIL;
    }
    return httpd_req_get_hdr_value_str(req, name, buf, cap);
}

static bool same_origin(httpd_req_t *req)
{
    char ip[16];
    char host[32];
    if (svc_wifi_get_ip(ip, sizeof(ip)) != ESP_OK ||
        hdr_get(req, "Host", host, sizeof(host)) != ESP_OK) {
        return false;
    }
    size_t il = strlen(ip);
    if (strncmp(host, ip, il) != 0 || (host[il] != '\0' && strcmp(host + il, ":80") != 0)) {
        return false;
    }
    char want[32];
    snprintf(want, sizeof(want), "http://%s", ip);
    size_t wl = strlen(want);
    char src[160];
    esp_err_t e = hdr_get(req, "Origin", src, sizeof(src));
    if (e == ESP_OK) {
        return strcmp(src, want) == 0 ||
               (strncmp(src, want, wl) == 0 && strcmp(src + wl, ":80") == 0);
    }
    if (e != ESP_ERR_NOT_FOUND) {
        return false;   // useknuta / necitelna hlavicka
    }
    if (hdr_get(req, "Referer", src, sizeof(src)) != ESP_OK) {
        return false;
    }
    if (strncmp(src, want, wl) != 0) {
        return false;
    }
    const char *rest = src + wl;
    if (strncmp(rest, ":80", 3) == 0) {
        rest += 3;
    }
    return rest[0] == '/' || rest[0] == '\0';
}

static esp_err_t send_403(httpd_req_t *req, const char *msg)
{
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, msg);
    return ESP_FAIL;
}

// ---------------- Nastaveni zarizeni (device.txt) ----------------

#define DEVICE_TXT        "/sdcard/device.txt"
#define DEVICE_TXT_MAX    2048   // strop vstupu i vystupu
#define SETTINGS_BODY_MAX 768

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, "not available in setup mode");
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_t p;
    page_begin(&p, req, "Nastaveni");
    page_send(&p, "<p><a href=/>&larr; Zpet</a></p>");

    char *cfg = malloc(DEVICE_TXT_MAX + 1);
    int n = (cfg != NULL) ? fs_read_all(DEVICE_TXT, cfg, DEVICE_TXT_MAX + 1) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;
    }
    if (cfg == NULL || n < 0 || !devcfg_editable(cfg, (size_t)n)) {
        page_send(&p, "<div class=card>Soubor device.txt nejde z webu upravit "
                      "(chybi SD karta, soubor je vetsi nez 2 kB, ma radek delsi nez "
                      "60 znaku nebo neni v cistem ASCII/UTF-8 bez BOM). "
                      "Upravte ho primo na karte.</div>");
        free(cfg);
        return page_end(&p);
    }
    // Hodnoty tak, jak je uvidi ctecky pri bootu.
    char v[DEVCFG_LINE_MAX + 4];   // hodnota se vzdy vejde (radek <= DEVCFG_LINE_MAX)
    bool left = !devcfg_get(cfg, (size_t)n, "orientation", v, sizeof(v)) || strcmp(v, "left") == 0;
    bool web_on = !devcfg_get(cfg, (size_t)n, "web_portal", v, sizeof(v)) || strcmp(v, "off") != 0;
    char gain[8] = "";
    if (devcfg_get(cfg, (size_t)n, "mic_gain", v, sizeof(v)) && devcfg_valid_gain(v)) {
        strlcpy(gain, v, sizeof(gain));   // jen cislice a tecka -> bezpecne do HTML
    }
    int limits[LIMIT_COUNT];
    for (int i = 0; i < LIMIT_COUNT; i++) {
        limits[i] = dev_limit_get(i, cfg, (size_t)n);
    }
    free(cfg);

    page_send(&p, "<form class=card method=POST action=/settings>"
                  "<label for=o>Orientace displeje</label><select id=o name=orientation>"
                  "<option value=left");
    page_send(&p, left ? " selected" : "");
    page_send(&p, ">Levak (vychozi)</option><option value=right");
    page_send(&p, left ? "" : " selected");
    page_send(&p, ">Pravak (otoceno o 180)</option></select>"
                  "<label for=g>Zisk mikrofonu v dB (prazdne = beze zmeny)</label>"
                  "<input id=g name=mic_gain inputmode=decimal maxlength=4 "
                  "placeholder=34.5 value=\"");
    page_send(&p, gain);
    page_send(&p, "\"><p class=mut>0 az 42, nejvys jedno desetinne misto. Vyssi = "
                  "hlasitejsi, ale vic sumu.</p>");
    for (int i = 0; i < LIMIT_COUNT; i++) {   // texty jsou konstanty z kodu
        const limit_desc_t *d = &dev_limits[i];
        char num[96];
        page_send(&p, "<label for=");
        page_send(&p, d->key);
        page_send(&p, ">");
        page_send(&p, d->label);
        snprintf(num, sizeof(num), "</label><input id=%s name=%s inputmode=numeric maxlength=4 value=%d>",
                 d->key, d->key, limits[i]);
        page_send(&p, num);
        page_send(&p, "<p class=mut>");
        page_send(&p, d->hint);
        snprintf(num, sizeof(num), " Vychozi %d.</p>", d->def);
        page_send(&p, num);
    }
    page_send(&p, "<label for=n1>Nove heslo portalu (prazdne = beze zmeny)</label>"
                  "<input id=n1 name=pass1 type=password autocomplete=new-password "
                  "maxlength=47>"
                  "<label for=n2>Nove heslo znovu</label>"
                  "<input id=n2 name=pass2 type=password autocomplete=new-password "
                  "maxlength=47>"
                  "<p class=mut>8 az 47 znaku, bez mezer a diakritiky. Jmeno zustava "
                  "admin. Spojeni neni sifrovane.</p>"
                  "<label for=w>Web portal</label><select id=w name=web_portal>"
                  "<option value=on");
    page_send(&p, web_on ? " selected" : "");
    page_send(&p, ">Zapnuty</option><option value=off");
    page_send(&p, web_on ? "" : " selected");
    page_send(&p, ">Vypnuty</option></select>"
                  "<label class=c><input type=checkbox name=confirm_off value=1> "
                  "Rozumim: vypnuty portal pujde zapnout jen upravou device.txt na "
                  "karte</label>"
                  "<button>Ulozit a restartovat</button></form>");
    return page_end(&p);
}

// Vysledek zpracovani formulare: NULL = ulozeno, jinak text chyby (nic se nezmenilo).
static const char *settings_apply(const char *body, size_t len)
{
    char orient[8], web[8], conf[4], gain[8], p1[DEVCFG_PASS_MAX + 2], p2[DEVCFG_PASS_MAX + 2];
    int r_o = form_field(body, len, "orientation", orient, sizeof(orient));
    int r_w = form_field(body, len, "web_portal", web, sizeof(web));
    int r_c = form_field(body, len, "confirm_off", conf, sizeof(conf));
    int r_g = form_field(body, len, "mic_gain", gain, sizeof(gain));
    int r_1 = form_field(body, len, "pass1", p1, sizeof(p1));
    int r_2 = form_field(body, len, "pass2", p2, sizeof(p2));

    // 1) Vse zvalidovat driv, nez se na cokoli sahne.
    if (!form_valid(body, len)) {
        return "Neplatny formular.";
    }
    int limits[LIMIT_COUNT];
    char limit_txt[LIMIT_COUNT][12];
    for (int i = 0; i < LIMIT_COUNT; i++) {
        char v[8];
        limits[i] = form_field(body, len, dev_limits[i].key, v, sizeof(v)) > 0
                        ? dev_limit_parse(i, v) : -1;
        if (limits[i] < 0) {
            return dev_limits[i].error;
        }
        snprintf(limit_txt[i], sizeof(limit_txt[i]), "%d", limits[i]);
    }
    if (r_o < 0 || !devcfg_valid_orientation(orient) || r_w < 0 || !devcfg_valid_onoff(web) ||
        r_c == FORM_BAD || r_g == FORM_BAD) {
        return "Neplatny formular.";
    }
    if (r_g > 0 && !devcfg_valid_gain(gain)) {
        return "Zisk mikrofonu musi byt cislo 0 az 42 (nejvys jedno desetinne misto).";
    }
    if (r_1 == FORM_BAD || r_2 == FORM_BAD) {
        return "Heslo je prilis dlouhe nebo obsahuje neplatny znak.";
    }
    bool new_pass = (r_1 > 0 || r_2 > 0);
    if (new_pass) {
        if (r_1 <= 0 || r_2 <= 0 || strcmp(p1, p2) != 0) {
            return "Hesla se neshoduji.";
        }
        if (!devcfg_valid_pass(p1)) {
            return "Heslo musi mit 8 az 47 znaku, bez mezer a diakritiky.";
        }
    }

    // 2) Rezervace restartu: od ted se nenahrava, neusina a worker stoji.
    if (!gate_acquire()) {
        return "Zarizeni prave nahrava nebo odesila. Zkuste to za chvili.";
    }

    const char *err = NULL;
    char *a = malloc(2 * (DEVICE_TXT_MAX + 1));
    char *b = (a != NULL) ? a + DEVICE_TXT_MAX + 1 : NULL;
    int n = (a != NULL) ? fs_read_all(DEVICE_TXT, a, DEVICE_TXT_MAX + 1) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;   // soubor neexistuje -> zalozi se
    }
    if (a == NULL) {
        err = "Malo pameti, zkuste to znovu.";
    } else if (n < 0 || !devcfg_editable(a, (size_t)n)) {
        err = "Soubor device.txt nejde z webu upravit. Upravte ho na karte.";
    }

    // 3) Zmenit jen klice, jejichz ucinna hodnota se lisi (ostatni radky beze zmeny).
    int changes = 0;
    if (err == NULL) {
        char v[DEVCFG_LINE_MAX + 4];
        bool left = !devcfg_get(a, (size_t)n, "orientation", v, sizeof(v)) || strcmp(v, "left") == 0;
        bool web_on = !devcfg_get(a, (size_t)n, "web_portal", v, sizeof(v)) || strcmp(v, "off") != 0;
        bool want_left = (strcmp(orient, "left") == 0);
        bool want_web = (strcmp(web, "on") == 0);
        bool gain_same = r_g > 0 && devcfg_get(a, (size_t)n, "mic_gain", v, sizeof(v)) &&
                         devcfg_gain_tenths(v) == devcfg_gain_tenths(gain);

        if (web_on && !want_web && !(r_c > 0 && strcmp(conf, "1") == 0)) {
            err = "Vypnuti portalu je potreba potvrdit zaskrtnutim.";
        }
        const char *keys[4 + LIMIT_COUNT];
        const char *vals[4 + LIMIT_COUNT];
        if (err == NULL) {
            if (left != want_left) { keys[changes] = "orientation"; vals[changes++] = orient; }
            if (web_on != want_web) { keys[changes] = "web_portal"; vals[changes++] = web; }
            if (r_g > 0 && !gain_same) { keys[changes] = "mic_gain"; vals[changes++] = gain; }
            if (new_pass) { keys[changes] = "web_pass"; vals[changes++] = p1; }
            for (int i = 0; i < LIMIT_COUNT; i++) {
                if (dev_limit_get(i, a, (size_t)n) != limits[i]) {
                    keys[changes] = dev_limits[i].key;
                    vals[changes++] = limit_txt[i];
                }
            }
            if (changes == 0) {
                err = "Zadna zmena.";
            }
        }
        char *src = a;
        char *dst = b;
        for (int i = 0; err == NULL && i < changes; i++) {
            n = devcfg_set(src, (size_t)n, keys[i], vals[i], dst, DEVICE_TXT_MAX + 1);
            if (n < 0) {
                err = "Soubor device.txt by byl prilis velky. Upravte ho na karte.";
                break;
            }
            char *t = src; src = dst; dst = t;
        }
        // 4) Zapis s obnovou po vypadku (viz fs_replace.h).
        if (err == NULL) {
            fs_replace_result_t r = fs_replace_commit(DEVICE_TXT, src, (size_t)n);
            if (r == FS_REPLACE_FAILED) {
                err = "Zapis na SD kartu selhal. Nastaveni se nezmenilo.";
            } else if (r == FS_REPLACE_PENDING) {
                // Zmena je potvrzena v logu; dokonci ji obnova pri startu.
                ESP_LOGW(TAG, "settings: prepis device.txt selhal, dokonci se po restartu");
            }
        }
    }
    free(a);
    if (err != NULL) {
        gate_release();
    } else {
        ESP_LOGI(TAG, "settings: ulozeno %d zmen, restart", changes);   // hodnoty se neloguji
    }
    return err;
}

// Spolecna ochrana formularu, ktere meni konfiguraci: jen v bezne siti, po
// prihlaseni, ze stranky portalu a ve spravnem typu. false = odpoved uz odesla
// a handler vraci *ret.
static bool form_post_allowed(httpd_req_t *req, esp_err_t *ret)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        *ret = send_403(req, "not available in setup mode");
        return false;
    }
    if (!auth_ok(req)) {
        // ESP_FAIL zavre spojeni: jinak by server docital telo i neprihlasenemu
        // (pomaly klient by zablokoval portal).
        send_401(req);
        *ret = ESP_FAIL;
        return false;
    }
    if (!same_origin(req)) {
        *ret = send_403(req, "request refused: open the portal by its IP address (http://<ip>/)");
        return false;
    }
    char ctype[48];
    if (hdr_get(req, "Content-Type", ctype, sizeof(ctype)) != ESP_OK ||
        strncasecmp(ctype, "application/x-www-form-urlencoded", 33) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "form expected");
        *ret = ESP_FAIL;
        return false;
    }
    return true;
}

static esp_err_t settings_post_handler(httpd_req_t *req)
{
    esp_err_t ret;
    if (!form_post_allowed(req, &ret)) {
        return ret;
    }
    int total = req->content_len;
    if (total > SETTINGS_BODY_MAX) {
        // Neprecitane telo -> ESP_FAIL zavre spojeni (zadne dopijeni).
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "body too long");
        return ESP_FAIL;
    }
    char body[SETTINGS_BODY_MAX + 1];
    int received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, body + received, total - received);
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    body[received] = '\0';

    const char *err = settings_apply(body, (size_t)received);
    if (err != NULL) {
        page_t p;
        page_begin(&p, req, "Nastaveni");
        page_send(&p, "<div class=card>");
        page_send(&p, err);   // konstanta z kodu
        page_send(&p, "</div><p><a href=/settings>&larr; Zpet</a></p>");
        return page_end(&p);
    }
    esp_err_t sent = send_message_page(req, "Ulozeno. Zarizeni se restartuje...");
    schedule_restart();
    return sent;
}

// ---------------- Prepisovaci server (server.txt) ----------------

#define SERVER_TXT        "/sdcard/server.txt"
#define SERVER_BODY_MAX   1024   // adresa a token po %-kodovani
#define SERVER_PENDING_MSG "Predchozi zmenu serveru nejde dokoncit (chyba SD karty). " \
                           "Zkontrolujte kartu a zarizeni restartujte."

// Uvolni buffer, ve kterem mohl byt token (prepis, ktery prekladac nevynecha).
static void secret_free(char *buf, size_t size)
{
    if (buf == NULL) {
        return;
    }
    mbedtls_platform_zeroize(buf, size);
    free(buf);
}

static const char *server_form_msg(server_form_res_t r)
{
    switch (r) {
    case SERVER_FORM_OK:           return NULL;
    case SERVER_FORM_NO_CHANGE:    return "Nic se nezmenilo, ulozene nastaveni plati dal. "
                                          "Zarizeni se nerestartuje.";
    case SERVER_FORM_BAD_URL:      return "Neplatna adresa. Musi zacinat https:// a mit nejvys 127 znaku. "
                                          "Nesifrovane http:// jde povolit jen pro jiny prepisovac.";
    case SERVER_FORM_BAD_TOKEN:    return "Token obsahuje mezeru nebo nepovoleny znak.";
    case SERVER_FORM_NEED_TOKEN:   return "Zadejte token. Pri zmene adresy nebo sluzby je potreba znovu, "
                                          "aby se puvodni token neposlal na jiny server.";
    case SERVER_FORM_NOT_EDITABLE: return "Soubor server.txt nejde z webu upravit. Upravte ho na karte.";
    case SERVER_FORM_TOO_LONG:     return "Soubor server.txt by byl prilis velky. Upravte ho na karte.";
    case SERVER_FORM_NO_MEM:       return "Malo pameti, zkuste to znovu.";
    }
    return "Neznama chyba.";
}

static esp_err_t server_get_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, "not available in setup mode");
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_t p;
    page_begin(&p, req, "Server");
    page_send(&p, "<p><a href=/>&larr; Zpet</a></p>");

    const size_t cap = SERVER_TXT_MAX + 1;
    char *cfg = malloc(cap);
    if (cfg != NULL && !fs_replace_recover(SERVER_TXT)) {
        page_send(&p, "<div class=card>" SERVER_PENDING_MSG "</div>");
        free(cfg);
        return page_end(&p);
    }
    int n = (cfg != NULL) ? fs_read_all(SERVER_TXT, cfg, cap) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;
    }
    if (cfg == NULL || n < 0 || !server_form_editable(cfg, (size_t)n)) {
        page_send(&p, "<div class=card>Soubor server.txt nejde z webu upravit "
                      "(chybi SD karta, soubor je vetsi nez 2 kB nebo neni v cistem "
                      "textu bez BOM). Upravte ho primo na karte.</div>");
        secret_free(cfg, cap);
        return page_end(&p);
    }
    char v[SERVER_LINE_MAX + 1];
    provider_kind_t kind = PROVIDER_KIND_INKSCRIPTIO;
    if (devcfg_get(cfg, (size_t)n, "provider", v, sizeof(v))) {
        provider_kind_parse(v, &kind);
    }
    bool http = false;
    if (devcfg_get(cfg, (size_t)n, "allow_insecure_http", v, sizeof(v))) {
        provider_yesno_parse(v, &http);
    }
    bool has_token = devcfg_get(cfg, (size_t)n, "token", v, sizeof(v)) && v[0] != '\0';
    mbedtls_platform_zeroize(v, sizeof(v));
    char url[SERVER_URL_MAX + 2];   // i s koncovym lomitkem
    if (!devcfg_get(cfg, (size_t)n, "url", url, sizeof(url))) {
        url[0] = '\0';
    }
    secret_free(cfg, cap);
    bool openai = (kind == PROVIDER_KIND_OPENAI);

    // Token se do stranky nevypisuje, takze musi byt videt aspon to, ze ulozeny je
    // (prazdne pole vypadalo jako nenastavene).
    const bool ready = url[0] != '\0' && (has_token || openai);
    page_send(&p, "<form class=card method=POST action=/server>");
    page_send(&p, ready ? "<span class=\"b ok\">Nastaveno</span>"
                        : "<span class=\"b wait\">Neni nastaveno</span>");
    page_send(&p, "<label for=k>Sluzba</label><select id=k name=provider>"
                  "<option value=inkscriptio");
    page_send(&p, openai ? "" : " selected");
    page_send(&p, ">InkScriptio</option><option value=openai");
    page_send(&p, openai ? " selected" : "");
    page_send(&p, ">Jiny prepisovac (OpenAI API)</option></select>"
                  "<label for=u>Adresa</label>"
                  "<input id=u name=url inputmode=url autocapitalize=off maxlength=127 "
                  "placeholder=\"https://prepis.example.cz\" value=\"");
    // Po kouscich: page_send_esc pojme jen kratky text (escape az 6x delsi).
    for (size_t off = 0, len = strlen(url); off < len; off += 24) {
        char part[25];
        strlcpy(part, url + off, sizeof(part));
        page_send_esc(&p, part);
    }
    page_send(&p, "\"><label for=t>Token ");
    page_send(&p, has_token ? "<span class=\"b ok\">Ulozen</span>"
                  : openai  ? "<span class=\"b mut\">Neni zadan</span>"
                            : "<span class=\"b wait\">Chybi</span>");
    page_send(&p, "</label><input id=t name=token type=password "
                  "autocomplete=new-password maxlength=95");
    page_send(&p, has_token ? " placeholder=\"&#8226;&#8226;&#8226;&#8226;&#8226;&#8226;"
                              "&#8226;&#8226;&#8226;&#8226;&#8226;&#8226;\"" : "");
    page_send(&p, "><p class=mut>");
    page_send(&p, has_token ? "Ulozeny token se z bezpecnostnich duvodu nezobrazuje. "
                              "Vyplnte jen pri zmene tokenu, adresy nebo sluzby."
                  : openai  ? "Jiny prepisovac token nemusi vyzadovat."
                            : "Zadejte token z InkScriptio.");
    page_send(&p, "</p><label class=c><input type=checkbox name=allow_http value=1");
    page_send(&p, http ? " checked" : "");
    page_send(&p, "> Povolit nesifrovane http (jen jiny prepisovac v domaci siti nebo VPN; "
                  "nahravky a token pak jdou siti citelne)</label>"
                  "<button>Ulozit a restartovat</button></form>"
                  "<p class=mut>Token zustava jen v zarizeni na SD karte (server.txt) a posila "
                  "se jen na server zadany vyse. Spojeni s timto portalem neni sifrovane. "
                  "Misto formulare muzete server.txt upravit primo na karte v pocitaci.</p>");
    return page_end(&p);
}

// Zpracovani formulare: NULL = ulozeno, jinak text chyby (nic se nezmenilo).
static const char *server_apply(const char *body, size_t len)
{
    server_form_t f = {0};
    char prov[16], http[4];
    if (!form_valid(body, len) ||
        form_field(body, len, "provider", prov, sizeof(prov)) <= 0 ||
        !provider_kind_parse(prov, &f.kind)) {
        return "Neplatny formular.";
    }
    int r_h = form_field(body, len, "allow_http", http, sizeof(http));
    if (r_h == FORM_BAD) {
        return "Neplatny formular.";
    }
    f.allow_http = (r_h > 0 && strcmp(http, "1") == 0);
    if (form_field(body, len, "url", f.url, sizeof(f.url)) < 0) {
        return server_form_msg(SERVER_FORM_BAD_URL);
    }
    if (form_field(body, len, "token", f.token, sizeof(f.token)) < 0) {
        return "Token je prilis dlouhy (nejvys 95 znaku) nebo obsahuje neplatny znak.";
    }
    if (!gate_acquire()) {
        mbedtls_platform_zeroize(&f, sizeof(f));
        return "Zarizeni prave nahrava nebo odesila. Zkuste to za chvili.";
    }

    const size_t cap = SERVER_TXT_MAX + 1;
    char *old = malloc(cap);
    char *out = malloc(cap);
    const char *err = NULL;
    if (old == NULL || out == NULL) {
        err = server_form_msg(SERVER_FORM_NO_MEM);
    } else if (!fs_replace_recover(SERVER_TXT)) {
        // Musi byt PRED ctenim: jinak by se zmena odvodila ze stareho obsahu a
        // obnova uvnitr fs_replace_commit by se hned prepsala.
        err = SERVER_PENDING_MSG;
    } else {
        int n = fs_read_all(SERVER_TXT, old, cap);
        if (n == FS_READ_MISSING) {
            n = 0;   // soubor neexistuje -> zalozi se
        }
        size_t out_len = 0;
        server_form_res_t r = (n < 0) ? SERVER_FORM_NOT_EDITABLE
                                      : server_form_apply(old, (size_t)n, &f, out, cap, &out_len);
        err = server_form_msg(r);
        if (err == NULL) {
            fs_replace_result_t w = fs_replace_commit(SERVER_TXT, out, out_len);
            if (w == FS_REPLACE_FAILED) {
                err = "Zapis na SD kartu selhal. Nastaveni se nezmenilo.";
            } else if (w == FS_REPLACE_PENDING) {
                ESP_LOGW(TAG, "server: prepis server.txt selhal, dokonci se po restartu");
            }
        }
    }
    mbedtls_platform_zeroize(&f, sizeof(f));
    secret_free(old, cap);
    secret_free(out, cap);
    if (err != NULL) {
        gate_release();
    } else {
        ESP_LOGI(TAG, "server: ulozeno, restart");   // hodnoty se neloguji
    }
    return err;
}

static esp_err_t server_post_handler(httpd_req_t *req)
{
    esp_err_t ret;
    if (!form_post_allowed(req, &ret)) {
        return ret;
    }
    size_t total = req->content_len;
    if (total > SERVER_BODY_MAX) {
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "body too long");
        return ESP_FAIL;
    }
    char *body = malloc(SERVER_BODY_MAX + 1);
    if (body == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    size_t received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, body + received, total - received);
        if (r <= 0) {
            secret_free(body, SERVER_BODY_MAX + 1);
            return ESP_FAIL;
        }
        received += (size_t)r;
    }
    body[received] = '\0';
    const char *err = server_apply(body, received);
    secret_free(body, SERVER_BODY_MAX + 1);
    if (err != NULL) {
        page_t p;
        page_begin(&p, req, "Server");
        page_send(&p, "<div class=card>");
        page_send(&p, err);   // konstanta z kodu
        page_send(&p, "</div><p><a href=/server>&larr; Zpet</a></p>");
        return page_end(&p);
    }
    esp_err_t sent = send_message_page(req, "Ulozeno. Zarizeni se restartuje...");
    schedule_restart();
    return sent;
}

static esp_err_t save_post_handler(httpd_req_t *req)
{
    // V rezimu nastaveni (AP) bez hesla. V beznem rezimu jen prihlaseny uzivatel
    // ze stranky portalu - jinak by kdokoli v LAN mohl prepsat ulozenou sit a
    // restartovat zarizeni.
    if (s_state != SVC_WIFI_PROVISIONING) {
        if (!auth_ok(req)) {
            // Telo se necte: ESP_FAIL zavre spojeni, jinak by server na svem
            // jedinem tasku cekal na zbytek tela (blokuje ostatni klienty).
            send_401(req);
            return ESP_FAIL;
        }
        if (!same_origin(req)) {
            return send_403(req, "request refused: open the portal by its IP address (http://<ip>/)");
        }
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
    // Cely formular musi byt platny (zadny NUL uvnitr tela, platne %xx) - jinak
    // by se napr. heslo za vlozenym NUL tise ulozilo jako prazdne.
    if (strlen(buf) != (size_t)received || !form_valid(buf, (size_t)received)) {
        return send_message_page(req, "Neplatny formular. <a href=/>Zpet</a>");
    }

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

    if (!gate_acquire()) {
        return send_message_page(req, "Zarizeni prave nahrava nebo odesila. "
                                      "<a href=/>Zkuste to za chvili</a>.");
    }
    esp_err_t err = creds_save(ssid, pass);
    if (err != ESP_OK) {
        gate_release();
        // Neresetuj - jinak by uzivatel skoncil v nekonecne provisioning smycce.
        ESP_LOGE(TAG, "creds_save failed: %s", esp_err_to_name(err));
        return send_message_page(req, "Chyba ulozeni (NVS). <a href=/>Zkuste znovu</a>.");
    }
    ESP_LOGI(TAG, "credentials saved for '%s', restarting", ssid);
    // Restart se planuje i kdyz odeslani stranky selze (credentials uz jsou ulozene).
    esp_err_t sent = send_message_page(req, "Ulozeno. Zarizeni se restartuje...");
    schedule_restart();
    return sent;
}

// Home page "Zmenit WiFi" -> smaz credentials a restartuj (nabootuje do portalu).
static esp_err_t reconfig_post_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, "not available in setup mode");
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    if (!same_origin(req)) {
        return send_403(req, "request refused: open the portal by its IP address (http://<ip>/)");
    }
    if (!gate_acquire()) {
        return send_message_page(req, "Zarizeni prave nahrava nebo odesila. "
                                      "<a href=/>Zkuste to za chvili</a>.");
    }
    if (svc_wifi_clear_credentials() != ESP_OK) {
        gate_release();
        return send_message_page(req, "Smazani WiFi selhalo (NVS). <a href=/>Zpet</a>");
    }
    ESP_LOGI(TAG, "reconfig requested, clearing WiFi + restart");
    esp_err_t sent = send_message_page(req,
        "Ulozena WiFi smazana, zarizeni se restartuje do rezimu nastaveni. "
        "Pokud je na karte wifi.txt, pouzije se pri startu znovu.");
    schedule_restart();
    return sent;
}

// Zmena WiFi v beznem rezimu: vyber site ze seznamu + heslo -> /save -> restart.
static esp_err_t wifi_get_handler(httpd_req_t *req)
{
    page_t p;
    if (s_state == SVC_WIFI_PROVISIONING) {
        return root_get_handler(req);   // v rezimu nastaveni je formular na "/"
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_begin(&p, req, "Zmena WiFi");
    page_send(&p, "<p><a href=/>&larr; Zpet</a></p>"
                  "<p class=mut>Po ulozeni se zarizeni restartuje a pripoji k vybrane "
                  "siti. Kdyz se pripojeni nepovede (spatne heslo, sit mimo dosah), "
                  "spusti rezim nastaveni - sit " SVC_WIFI_AP_SSID ".</p>");
    if (access(SVC_WIFI_CONFIG_FILE, F_OK) == 0) {
        page_send(&p, "<p class=mut><b>Pozor:</b> na karte je wifi.txt - sit z nej ma "
                      "pri startu prednost pred siti ulozenou zde.</p>");
    }
    send_wifi_form(&p);
    // Potvrzeni bez JS: tlacitko je az v rozbalenem <details>.
    page_send(&p,
        "<details class=card><summary>Jen smazat ulozenou sit</summary>"
        "<p class=mut>Smaze ulozenou sit a restartuje zarizeni do rezimu "
        "nastaveni.</p><form method=POST action=/reconfig>"
        "<button class=sec>Smazat WiFi a restartovat</button></form></details>");
    return page_end(&p);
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
    esp_err_t r = httpd_resp_send(req, "Otevri http://192.168.4.1/", HTTPD_RESP_USE_STRLEN);
    // Pozadavek s telem (neni to sonda pripojeni): spojeni zavrit, telo necist.
    return (r == ESP_OK && req->content_len == 0) ? ESP_OK : ESP_FAIL;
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
    cfg.max_uri_handlers = 12;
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
    httpd_uri_t set_get  = { .uri = "/settings",   .method = HTTP_GET,  .handler = settings_get_handler };
    httpd_uri_t set_post = { .uri = "/settings",   .method = HTTP_POST, .handler = settings_post_handler };
    httpd_uri_t wifi     = { .uri = "/wifi",       .method = HTTP_GET,  .handler = wifi_get_handler };
    httpd_uri_t srv_get  = { .uri = "/server",     .method = HTTP_GET,  .handler = server_get_handler };
    httpd_uri_t srv_post = { .uri = "/server",     .method = HTTP_POST, .handler = server_post_handler };
    const httpd_uri_t *all[] = { &root, &save, &reconfig, &recs, &rec, &set_get, &set_post, &wifi, &srv_get, &srv_post };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {   // limit: cfg.max_uri_handlers
        if (httpd_register_uri_handler(s_httpd, all[i]) != ESP_OK) {
            ESP_LOGE(TAG, "registrace %s selhala", all[i]->uri);
        }
    }
}

// Po uspesnem STA pripojeni: nacti web config z SD a spust web (pokud zapnuty).
// Bezi v kontextu svc_wifi_start (dost stacku na SD I/O + mbedtls).
static void start_web_if_enabled(void)
{
    web_load_cfg();
    if (s_web_locked || s_web_cfg_bad) {
        ESP_LOGE(TAG, "web portal zamcen (device.txt neni duveryhodny)");
        return;
    }
    if (s_web_enabled) {
        start_httpd();
    } else {
        ESP_LOGI(TAG, "web portal disabled (device.txt web_portal=off)");
    }
}

esp_err_t svc_wifi_start_portal(void)
{
    // Sit nastaveni je chranena heslem zarizeni. Bez platneho hesla se AP
    // nespusti (prazdne heslo = otevrena sit, kratsi nez 8 driver odmitne).
    if (!devpass_valid(s_dev_pass)) {
        ESP_LOGE(TAG, "sit nastaveni nejde spustit: chybi heslo zarizeni");
        s_state = SVC_WIFI_DISCONNECTED;
        return ESP_ERR_INVALID_STATE;
    }
    // V rezimu nastaveni portal nevyzaduje prihlaseni -> bezici STA portal
    // musi skoncit DRIV, nez se stav prepne (jinak by byl chvili otevreny v LAN).
    if (s_httpd != NULL) {
        if (httpd_stop(s_httpd) != ESP_OK) {
            ESP_LOGE(TAG, "sit nastaveni nejde spustit: bezici portal nejde zastavit");
            return ESP_FAIL;   // stav i server zustavaji, jak byly (dal pod heslem)
        }
        s_httpd = NULL;
    }
    s_state = SVC_WIFI_PROVISIONING;
    esp_wifi_stop();
    s_started = false;

    // Vynuluj STA config, at se driver nesnazi na pozadi pripojovat ke stare
    // (nefunkcni) siti - to by rozbilo scan a shazovalo klienty z AP.
    wifi_config_t empty = {0};
    esp_wifi_set_config(WIFI_IF_STA, &empty);

    wifi_config_t ap = {0};
    strncpy((char *)ap.ap.ssid, SVC_WIFI_AP_SSID, sizeof(ap.ap.ssid) - 1);
    strncpy((char *)ap.ap.password, s_dev_pass, sizeof(ap.ap.password) - 1);
    ap.ap.ssid_len       = strlen(SVC_WIFI_AP_SSID);
    ap.ap.channel        = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode       = WIFI_AUTH_WPA2_PSK;

    // APSTA: AP pro portal + STA aktivni kvuli skenovani okolnich siti.
    // Chyba se vraci volajicimu (zadny abort): zarizeni dal nahrava i bez site.
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err == ESP_OK) {
        err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    }
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sit nastaveni nejde spustit: %s", esp_err_to_name(err));
        s_state = SVC_WIFI_DISCONNECTED;
        return err;
    }
    s_started = true;

    start_httpd();
    if (s_httpd == NULL) {
        // AP bezi, ale stranka nastaveni ne: displej to pozna podle portal_info
        ESP_LOGE(TAG, "sit nastaveni bezi bez stranky nastaveni (httpd se nespustil)");
        return ESP_FAIL;
    }
    httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, captive_404_handler);
    static bool s_dns_started = false;
    if (!s_dns_started) {
        s_dns_started = xTaskCreate(captive_dns_task, "captive_dns", 3072, NULL, 4, NULL) == pdPASS;
    }
    // heslo site se neloguje - je na displeji
    ESP_LOGI(TAG, "provisioning portal: connect to '%s', open http://192.168.4.1", SVC_WIFI_AP_SSID);
    return ESP_OK;
}

esp_err_t svc_wifi_start(void)
{
    char ssid[33] = {0};
    char pass[65] = {0};

    // Priorita: 1) /sdcard/wifi.txt  2) NVS  3) SoftAP portal.
    // Zadna vychozi sit: verejny firmware by se sam pripojil k hotspotu, jehoz
    // jmeno a heslo si kazdy precte z binarky.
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

    // 3) SoftAP provisioning portal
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
    // Status task bezi uz pred svc_wifi_init; dotaz na netif pred esp_netif_init
    // bere neexistujici semafor lwIP -> assert -> restart pri startu.
    if (!s_netif_ready) {
        return ESP_ERR_INVALID_STATE;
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

#include "svc_wifi.h"
#include "portal_html.h"
#include "portal_page.h"
#include "devcfg.h"
#include "dev_limits.h"
#include "formenc.h"
#include "devpass.h"
#include "server_form.h"
#include "types_form.h"
#include "svc_types.h"
#include "svc_inkscriptio.h"
#include "fs_replace.h"
#include "i18n.h"
#include "svc_lang.h"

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
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

static const char *TAG = "svc_wifi";

#define NVS_NS          "wificfg"
#define NVS_KEY_SSID    "ssid"
#define NVS_KEY_PASS    "pass"
#define STA_MAX_RETRY   5
#define STA_TIMEOUT_MS  15000
#define HTTPD_MIN_HEAP  (16 * 1024)   // zasobnik serveru + tabulka adres s rezervou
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
static SemaphoreHandle_t s_ps_lock = NULL;   // power save, see power_save_need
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

static bool host_is_other(httpd_req_t *req);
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
    s_ps_lock = xSemaphoreCreateMutex();
    if (s_events == NULL || s_ps_lock == NULL) {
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

void svc_wifi_portal_used(void)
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
        svc_wifi_portal_used();
        return true;
    }
    char hdr[128];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK) {
        return false;
    }
    bool ok = s_expected_auth[0] != '\0' && strcmp(hdr, s_expected_auth) == 0;
    if (ok) {
        svc_wifi_portal_used();
    }
    return ok;
}

static esp_err_t send_401(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"InkScriptio Go\"");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, _("Sign in to continue."));
    return ESP_OK;
}

// ---------------- Web portal: sdilena sablona stranky ----------------

// Texts used in more places.
static const char *msg_setup_mode(void)  { return _("Not available in Wi-Fi setup mode."); }
static const char *msg_origin(void)      { return _("Request refused. Open the portal at the IP address of the device."); }
static const char *msg_bad_form(void)    { return _("Invalid form."); }
static const char *msg_long_form(void)   { return _("The form is too long."); }
static const char *msg_no_memory(void)   { return _("Not enough memory, try again."); }
static const char *msg_busy(void)        { return _("The device is recording or uploading. Try again in a moment."); }
static const char *msg_card_write(void)  { return _("Writing to the SD card failed. The settings have not changed."); }
static const char *msg_nvs_write(void)   { return _("Saving to the device memory failed. Try again."); }
static const char *msg_saved(void)       { return _("Saved. The device is restarting..."); }

static void send_back(page_t *p, const char *href)
{
    page_send(p, "<p><a href=");
    page_send(p, href);
    page_el(p, ">&larr; ", _("Back"), "</a></p>");
}

// A settings page that shows only an error.
static esp_err_t send_error_page(httpd_req_t *req, const char *title, const char *text, const char *back)
{
    page_t p;
    page_begin_nav(&p, req, title, PAGE_SETTINGS);
    page_el(&p, "<div class=card>", text, "</div>");
    send_back(&p, back);
    return page_end(&p);
}

// A page with one message, back = address of the link under it or NULL.
static esp_err_t send_message_page(httpd_req_t *req, const char *text, const char *back)
{
    page_t p;
    page_begin(&p, req, "InkScriptio Go");
    page_el(&p, "<div class=card>", text, "</div>");
    if (back != NULL) {
        send_back(&p, back);
    }
    return page_end(&p);
}

// Formular vyberu WiFi: naskenuje okolni site a nabidne je jako tlacitka.
// Pouziva ho rezim nastaveni (AP) i stranka /wifi v beznem rezimu.
static void send_wifi_form(page_t *p)
{
    page_el(p, "<form class=card method=POST action=/save><h2>1. ", _("Choose a network"), "</h2>");
    page_el(p, "<p id=ld class=mut>", _("Looking for networks nearby, one moment..."), "</p>");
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
                page_text(p, ssid);
                page_send(p, "\" onclick=\"pk(this)\">");
                page_text(p, ssid);
                page_send(p, "</button>");
                shown++;
            }
        }
    }

    page_send(p, "<style>#ld{display:none}</style>");   // hledani skoncilo
    page_el(p, "<p class=mut>", shown == 0
        ? _("No network found. Load the page again or type the name of the network below.")
        : _("Is the network not in the list? Type its name below."), "</p>");
    page_send(p,
        // pk: oznaci vybranou sit, vyplni nazev a skoci na heslo. Rucni psani
        // nazvu oznaceni zrusi (un).
        "<script>function un(){document.querySelectorAll('.net.on').forEach("
        "function(b){b.classList.remove('on')})}"
        "function pk(b){un();b.classList.add('on');"
        "document.getElementById('ss').value=b.dataset.s;"
        "document.getElementById('pw').focus()}</script>");
    page_el(p, "<h2>2. ", _("Sign in to the network"), "</h2>");
    page_el(p, "<label for=ss>", _("Network name"), "</label>"
        "<input id=ss name=ssid autocomplete=off autocapitalize=none "
        "autocorrect=off spellcheck=false oninput=un()>");
    page_el(p, "<label for=pw>", _("Password"), "</label>"
        "<input id=pw name=pass type=password autocomplete=off autocapitalize=none>"
        "<label class=c><input type=checkbox "
        "onclick=\"document.getElementById('pw').type=this.checked?'text':'password'\"> ");
    page_el(p, "", _("Show password"), "</label>");
    page_el(p, "<button>", _("Save and connect"), "</button></form>");
}

// The other languages, for the first page of setup mode.
static void send_lang_buttons(page_t *p)
{
    page_send(p, "<form class=p method=POST action=/lang>");
    for (int i = 0; i < i18n_count(); i++) {
        if (i != i18n_current()) {
            page_el(p, "<button class=q name=lang value=", i18n_code(i), ">");
            page_el(p, "", i18n_name(i), "</button>");
        }
    }
    page_send(p, "</form>");
}

// Root: naskenuje okolni WiFi a nabidne SSID jako seznam (datalist) - uzivatel
// vybere nebo dopise skryte SSID a zada jen heslo.
static esp_err_t root_get_handler(httpd_req_t *req)
{
    page_t p;

    // Pripojeno k WiFi (STA) -> rovnou nahravky (pod zamkem).
    if (s_state != SVC_WIFI_PROVISIONING) {
        if (!auth_ok(req)) {
            return send_401(req);
        }
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/recordings");
        return httpd_resp_sendstr(req, "");
    }

    // The DNS of setup mode answers every name. The page must be at the address of
    // the device, otherwise its own forms would look like coming from elsewhere.
    if (host_is_other(req)) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_sendstr(req, "");
    }

    // Provisioning (AP) -> scan okolnich siti + setup formular.
    page_begin(&p, req, "InkScriptio Go - Wi-Fi");
    send_lang_buttons(&p);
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

// Dalsi stranky portalu (svc_portal); registruje main.
static esp_err_t (*s_portal_ext)(httpd_handle_t) = NULL;
static bool s_httpd_failed = false;   // web se nepodarilo spustit (displej to ukaze)

static void (*s_portal_started)(void) = NULL;

void svc_wifi_set_portal_ext(esp_err_t (*reg)(httpd_handle_t), void (*started)(void))
{
    s_portal_ext = reg;
    s_portal_started = started;
}

void svc_wifi_portal_info(svc_wifi_portal_info_t *out)
{
    memset(out, 0, sizeof(*out));
    svc_wifi_state_t st = s_state;
    if (st == SVC_WIFI_PROVISIONING && s_httpd_failed) {
        out->mode = SVC_WIFI_PORTAL_ERROR;   // sit bezi, stranka nastaveni ne
        return;
    }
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
    } else if (s_httpd_failed) {
        out->mode = SVC_WIFI_PORTAL_ERROR;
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

// The page was opened under another name than the address of the device.
static bool host_is_other(httpd_req_t *req)
{
    char ip[16], host[32];
    esp_err_t e = hdr_get(req, "Host", host, sizeof(host));
    if (e == ESP_ERR_NOT_FOUND || svc_wifi_get_ip(ip, sizeof(ip)) != ESP_OK) {
        return false;
    }
    size_t il = strlen(ip);
    return e != ESP_OK || strncmp(host, ip, il) != 0 ||
           (host[il] != '\0' && strcmp(host + il, ":80") != 0);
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
    return page_error(req, "403 Forbidden", msg);
}

bool svc_wifi_portal_guard(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {   // bez hesla -> jen nastaveni WiFi
        send_403(req, msg_setup_mode());
        return false;
    }
    if (!auth_ok(req)) {
        send_401(req);
        return false;
    }
    return true;
}

bool svc_wifi_portal_same_origin(httpd_req_t *req)
{
    return same_origin(req);
}

bool svc_wifi_portal_server_missing(void)
{
    struct stat st;
    return stat("/sdcard/server.txt", &st) != 0 && errno == ENOENT;
}

// ---------------- Nastaveni zarizeni (device.txt) ----------------

#define DEVICE_TXT        "/sdcard/device.txt"
#define DEVICE_TXT_MAX    2048   // strop vstupu i vystupu
#define SETTINGS_BODY_MAX 768

static esp_err_t settings_get_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, msg_setup_mode());
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_t p;
    page_begin_nav(&p, req, _("Settings"), PAGE_SETTINGS);
    char ip[16] = "?";
    svc_wifi_get_ip(ip, sizeof(ip));
    page_el(&p, "<div class=card>", _("Connected to Wi-Fi"), " <span class=mut>IP: ");
    page_send(&p, ip);
    page_el(&p, "</span><br><a class='btn q' href=/wifi>", _("Change Wi-Fi"), "</a> ");
    page_el(&p, "<a class='btn q' href=/server>", _("Server"), "</a> ");
    page_el(&p, "<a class='btn q' href=/types>", _("Recording types"), "</a></div>");

    char *cfg = malloc(DEVICE_TXT_MAX + 1);
    int n = (cfg != NULL) ? fs_read_all(DEVICE_TXT, cfg, DEVICE_TXT_MAX + 1) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;
    }
    if (cfg == NULL || n < 0 || !devcfg_editable(cfg, (size_t)n)) {
        page_el(&p, "<div class=card>", _("The portal cannot change device.txt (no SD card, the file is "
                "larger than 2 kB, has a line longer than 60 characters or is not plain ASCII/UTF-8 "
                "without BOM). Edit it on the SD card."), "</div>");
        free(cfg);
        return page_end(&p);
    }
    // Hodnoty tak, jak je uvidi ctecky pri bootu.
    char v[DEVCFG_LINE_MAX + 4];   // hodnota se vzdy vejde (radek <= DEVCFG_LINE_MAX)
    bool left = !devcfg_get(cfg, (size_t)n, "orientation", v, sizeof(v)) || strcmp(v, "left") == 0;
    bool web_on = !devcfg_get(cfg, (size_t)n, "web_portal", v, sizeof(v)) || strcmp(v, "off") != 0;
    bool clicks_on = !devcfg_get(cfg, (size_t)n, "click_filter", v, sizeof(v)) || strcmp(v, "off") != 0;
    char gain[8] = "";
    if (devcfg_get(cfg, (size_t)n, "mic_gain", v, sizeof(v)) && devcfg_valid_gain(v)) {
        strlcpy(gain, v, sizeof(gain));   // jen cislice a tecka -> bezpecne do HTML
    }
    int limits[LIMIT_COUNT];
    for (int i = 0; i < LIMIT_COUNT; i++) {
        limits[i] = dev_limit_get(i, cfg, (size_t)n);
    }
    free(cfg);

    page_el(&p, "<form class=card method=POST action=/settings><label for=l>", _("Language"),
            i18n_current() != 0 ? " / Language" : "");
    page_send(&p, "</label><select id=l name=lang>");
    for (int i = 0; i < i18n_count(); i++) {
        page_el(&p, "<option value=", i18n_code(i), i == i18n_current() ? " selected>" : ">");
        page_el(&p, "", i18n_name(i), "</option>");
    }
    page_el(&p, "</select><label for=o>", _("Display orientation"), "</label><select id=o name=orientation><option value=left");
    page_el(&p, left ? " selected>" : ">", _("Left-handed (default)"), "</option><option value=right");
    page_el(&p, left ? ">" : " selected>", _("Right-handed (turned by 180 degrees)"), "</option></select>");
    page_el(&p, "<label for=g>", _("Microphone gain in dB (empty = no change)"), "</label>"
            "<input id=g name=mic_gain inputmode=decimal maxlength=4 placeholder=34.5 value=\"");
    page_send(&p, gain);
    page_el(&p, "\"><p class=mut>", _("0 to 42, at most one decimal place. Higher = louder, but more noise."),
            "</p>");
    for (int i = 0; i < LIMIT_COUNT; i++) {
        const limit_desc_t *d = &dev_limits[i];
        char num[96];
        page_send(&p, "<label for=");
        page_send(&p, d->key);
        page_el(&p, ">", i18n_tr(d->label), "</label>");
        snprintf(num, sizeof(num), "<input id=%s name=%s inputmode=numeric maxlength=4 value=%d>",
                 d->key, d->key, limits[i]);
        page_send(&p, num);
        page_el(&p, "<p class=mut>", i18n_tr(d->hint), " ");
        page_textf(&p, _("Default: %d."), d->def);
        page_send(&p, "</p>");
    }
    page_el(&p, "<label for=k>", _("Lower button clicks"), "</label><select id=k name=click_filter><option value=on");
    page_el(&p, clicks_on ? " selected>" : ">", _("On"), "</option><option value=off");
    page_el(&p, clicks_on ? ">" : " selected>", _("Off"), "</option></select>");
    page_el(&p, "<p class=mut>", _("Lowers the click of a button in the recording. A bit of a word spoken "
            "exactly at that moment can be lost. Applies to new recordings."), "</p>");
    page_el(&p, "<label for=n1>", _("New portal password (empty = no change)"), "</label>"
            "<input id=n1 name=pass1 type=password autocomplete=new-password maxlength=47>");
    page_el(&p, "<label for=n2>", _("New password again"), "</label>"
            "<input id=n2 name=pass2 type=password autocomplete=new-password maxlength=47>");
    page_el(&p, "<p class=mut>", _("8 to 47 characters, no spaces or accented letters. The user name stays "
            "admin. The connection is not encrypted."), "</p>");
    page_el(&p, "<label for=w>", _("Web portal"), "</label><select id=w name=web_portal><option value=on");
    page_el(&p, web_on ? " selected>" : ">", _("On"), "</option><option value=off");
    page_el(&p, web_on ? ">" : " selected>", _("Off"), "</option></select>");
    page_el(&p, "<label class=c><input type=checkbox name=confirm_off value=1> ",
            _("I understand: a portal that is off can be turned on only by editing device.txt on the SD card"),
            "</label>");
    page_el(&p, "<button>", _("Save and restart"), "</button></form>");
    return page_end(&p);
}

static bool lang_exists(const char *code)
{
    for (int i = 0; i < i18n_count(); i++) {
        if (strcmp(code, i18n_code(i)) == 0) {
            return true;
        }
    }
    return false;
}

// Vysledek zpracovani formulare: NULL = ulozeno, jinak text chyby (nic se nezmenilo).
static const char *settings_apply(const char *body, size_t len)
{
    char lang[16], orient[8], web[8], clicks[8], conf[4], gain[8], p1[DEVCFG_PASS_MAX + 2], p2[DEVCFG_PASS_MAX + 2];
    int r_l = form_field(body, len, "lang", lang, sizeof(lang));
    int r_o = form_field(body, len, "orientation", orient, sizeof(orient));
    int r_w = form_field(body, len, "web_portal", web, sizeof(web));
    int r_k = form_field(body, len, "click_filter", clicks, sizeof(clicks));
    int r_c = form_field(body, len, "confirm_off", conf, sizeof(conf));
    int r_g = form_field(body, len, "mic_gain", gain, sizeof(gain));
    int r_1 = form_field(body, len, "pass1", p1, sizeof(p1));
    int r_2 = form_field(body, len, "pass2", p2, sizeof(p2));

    // 1) Vse zvalidovat driv, nez se na cokoli sahne.
    if (!form_valid(body, len)) {
        return msg_bad_form();
    }
    int limits[LIMIT_COUNT];
    char limit_txt[LIMIT_COUNT][12];
    for (int i = 0; i < LIMIT_COUNT; i++) {
        char v[8];
        limits[i] = form_field(body, len, dev_limits[i].key, v, sizeof(v)) > 0
                        ? dev_limit_parse(i, v) : -1;
        if (limits[i] < 0) {
            return i18n_tr(dev_limits[i].error);
        }
        snprintf(limit_txt[i], sizeof(limit_txt[i]), "%d", limits[i]);
    }
    if (r_l <= 0 || !lang_exists(lang) || r_o < 0 || !devcfg_valid_orientation(orient) || r_w < 0 || !devcfg_valid_onoff(web) ||
        r_k < 0 || !devcfg_valid_onoff(clicks) || r_c == FORM_BAD || r_g == FORM_BAD) {
        return msg_bad_form();
    }
    if (r_g > 0 && !devcfg_valid_gain(gain)) {
        return _("The microphone gain must be a number from 0 to 42 (at most one decimal place).");
    }
    if (r_1 == FORM_BAD || r_2 == FORM_BAD) {
        return _("The password is too long or contains an invalid character.");
    }
    bool new_pass = (r_1 > 0 || r_2 > 0);
    if (new_pass) {
        if (r_1 <= 0 || r_2 <= 0 || strcmp(p1, p2) != 0) {
            return _("The passwords do not match.");
        }
        if (!devcfg_valid_pass(p1)) {
            return _("The password must have 8 to 47 characters, no spaces or accented letters.");
        }
    }

    // 2) Rezervace restartu: od ted se nenahrava, neusina a worker stoji.
    if (!gate_acquire()) {
        return msg_busy();
    }

    const char *err = NULL;
    char *a = malloc(2 * (DEVICE_TXT_MAX + 1));
    char *b = (a != NULL) ? a + DEVICE_TXT_MAX + 1 : NULL;
    int n = (a != NULL) ? fs_read_all(DEVICE_TXT, a, DEVICE_TXT_MAX + 1) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;   // soubor neexistuje -> zalozi se
    }
    if (a == NULL) {
        err = msg_no_memory();
    } else if (n < 0 || !devcfg_editable(a, (size_t)n)) {
        err = _("The portal cannot change device.txt. Edit it on the SD card.");
    }

    // 3) Zmenit jen klice, jejichz ucinna hodnota se lisi (ostatni radky beze zmeny).
    int changes = 0;
    if (err == NULL) {
        const bool new_lang = strcmp(lang, i18n_code(i18n_current())) != 0;
        bool lang_on_card = false;
        char v[DEVCFG_LINE_MAX + 4];
        bool left = !devcfg_get(a, (size_t)n, "orientation", v, sizeof(v)) || strcmp(v, "left") == 0;
        bool web_on = !devcfg_get(a, (size_t)n, "web_portal", v, sizeof(v)) || strcmp(v, "off") != 0;
        bool want_left = (strcmp(orient, "left") == 0);
        bool clicks_on = !devcfg_get(a, (size_t)n, "click_filter", v, sizeof(v)) || strcmp(v, "off") != 0;
        bool want_clicks = (strcmp(clicks, "on") == 0);
        bool want_web = (strcmp(web, "on") == 0);
        bool gain_same = r_g > 0 && devcfg_get(a, (size_t)n, "mic_gain", v, sizeof(v)) &&
                         devcfg_gain_tenths(v) == devcfg_gain_tenths(gain);

        if (web_on && !want_web && !(r_c > 0 && strcmp(conf, "1") == 0)) {
            err = _("Tick the box to confirm turning the portal off.");
        }
        const char *keys[6 + LIMIT_COUNT];
        const char *vals[6 + LIMIT_COUNT];
        if (err == NULL) {
            // The card decides about the language when it is there, otherwise NVS.
            lang_on_card = devcfg_get(a, (size_t)n, SVC_LANG_KEY, v, sizeof(v));
            if (new_lang && lang_on_card) { keys[changes] = SVC_LANG_KEY; vals[changes++] = lang; }
            if (left != want_left) { keys[changes] = "orientation"; vals[changes++] = orient; }
            if (web_on != want_web) { keys[changes] = "web_portal"; vals[changes++] = web; }
            if (clicks_on != want_clicks) { keys[changes] = "click_filter"; vals[changes++] = clicks; }
            if (r_g > 0 && !gain_same) { keys[changes] = "mic_gain"; vals[changes++] = gain; }
            if (new_pass) { keys[changes] = "web_pass"; vals[changes++] = p1; }
            for (int i = 0; i < LIMIT_COUNT; i++) {
                if (dev_limit_get(i, a, (size_t)n) != limits[i]) {
                    keys[changes] = dev_limits[i].key;
                    vals[changes++] = limit_txt[i];
                }
            }
            if (changes == 0 && !new_lang) {
                err = _("Nothing has changed.");
            }
        }
        char *src = a;
        char *dst = b;
        for (int i = 0; err == NULL && i < changes; i++) {
            n = devcfg_set(src, (size_t)n, keys[i], vals[i], dst, DEVICE_TXT_MAX + 1);
            if (n < 0) {
                err = _("device.txt would be too large. Edit it on the SD card.");
                break;
            }
            char *t = src; src = dst; dst = t;
        }
        const bool lang_nvs_first = err == NULL && new_lang && !lang_on_card;
        if (lang_nvs_first && !svc_lang_store(lang)) {
            err = msg_nvs_write();
        }
        // 4) Zapis s obnovou po vypadku (viz fs_replace.h).
        if (err == NULL && changes > 0) {
            fs_replace_result_t r = fs_replace_commit(DEVICE_TXT, src, (size_t)n);
            if (r == FS_REPLACE_FAILED) {
                err = msg_card_write();
                if (lang_nvs_first && !svc_lang_store(i18n_code(i18n_current()))) {
                    ESP_LOGE(TAG, "settings: the new language stays stored");
                }
            } else if (r == FS_REPLACE_PENDING) {
                // Zmena je potvrzena v logu; dokonci ji obnova pri startu.
                ESP_LOGW(TAG, "settings: prepis device.txt selhal, dokonci se po restartu");
            }
        }
        if (err == NULL && new_lang && lang_on_card) {
            svc_lang_store(lang);   // for the day the card is not there; it logs a failure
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
        *ret = send_403(req, msg_setup_mode());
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
        *ret = send_403(req, msg_origin());
        return false;
    }
    char ctype[48];
    if (hdr_get(req, "Content-Type", ctype, sizeof(ctype)) != ESP_OK ||
        strncasecmp(ctype, "application/x-www-form-urlencoded", 33) != 0) {
        *ret = page_error(req, "400 Bad Request", msg_bad_form());
        return false;
    }
    return true;
}

// Stores the language chosen in setup mode, NULL = stored. Same order as in
// settings_apply: a key on the card decides, otherwise NVS.
static const char *lang_save(const char *code)
{
    char v[DEVCFG_LINE_MAX + 4];
    char *a = malloc(2 * (DEVICE_TXT_MAX + 1));
    if (a == NULL) {
        return msg_no_memory();
    }
    char *b = a + DEVICE_TXT_MAX + 1;
    const char *err = NULL;
    bool on_card = false;
    int n = fs_replace_recover(DEVICE_TXT) ? fs_read_all(DEVICE_TXT, a, DEVICE_TXT_MAX + 1) : FS_READ_ERROR;
    if (n == FS_READ_ERROR) {
        err = _("The portal cannot change device.txt. Edit it on the SD card.");
    } else if (n > 0 && devcfg_get(a, (size_t)n, SVC_LANG_KEY, v, sizeof(v))) {
        on_card = true;
        int m = devcfg_editable(a, (size_t)n)
                    ? devcfg_set(a, (size_t)n, SVC_LANG_KEY, code, b, DEVICE_TXT_MAX + 1) : -1;
        if (m < 0) {
            err = _("The portal cannot change device.txt. Edit it on the SD card.");
        } else if (fs_replace_commit(DEVICE_TXT, b, (size_t)m) == FS_REPLACE_FAILED) {
            err = msg_card_write();
        }
    }
    free(a);
    if (err == NULL && !svc_lang_store(code) && !on_card) {
        err = msg_nvs_write();
    }
    return err;
}

// Setup mode has no password: only from its own page, and only for a known language.
static esp_err_t lang_post_handler(httpd_req_t *req)
{
    if (s_state != SVC_WIFI_PROVISIONING) {
        return page_error(req, "404 Not Found", _("The page does not exist."));
    }
    if (!same_origin(req)) {
        return send_403(req, msg_origin());
    }
    char body[64], ctype[48], code[16];
    size_t total = req->content_len, got = 0;
    if (total >= sizeof(body) ||
        hdr_get(req, "Content-Type", ctype, sizeof(ctype)) != ESP_OK ||
        strncasecmp(ctype, "application/x-www-form-urlencoded", 33) != 0) {
        return page_error(req, "400 Bad Request", msg_bad_form());
    }
    while (got < total) {
        int r = httpd_req_recv(req, body + got, total - got);
        if (r <= 0) {
            return ESP_FAIL;
        }
        got += (size_t)r;
    }
    if (!form_valid(body, got) || form_field(body, got, "lang", code, sizeof(code)) <= 0 ||
        !lang_exists(code)) {
        return page_error(req, "400 Bad Request", msg_bad_form());
    }
    svc_wifi_portal_used();
    const char *err = lang_save(code);
    if (err != NULL) {
        return send_message_page(req, err, "/");
    }
    i18n_select(code);      // the display follows within seconds, an open menu when opened again
    ESP_LOGI(TAG, "language %s", code);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_sendstr(req, "");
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
        return page_error(req, "413 Content Too Large", msg_long_form());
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
        return send_error_page(req, _("Settings"), err, "/settings");
    }
    esp_err_t sent = send_message_page(req, msg_saved(), NULL);
    schedule_restart();
    return sent;
}

// ---------------- Prepisovaci server (server.txt) ----------------

#define SERVER_TXT        "/sdcard/server.txt"
#define SERVER_BODY_MAX   1536   // address and token after percent-encoding

static const char *server_pending_msg(void)
{
    return _("The previous change of the server could not be finished (SD card error). "
             "Check the SD card and restart the device.");
}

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
    case SERVER_FORM_NO_CHANGE:    return _("Nothing has changed, the saved settings still apply. "
                                            "The device will not restart.");
    case SERVER_FORM_BAD_URL:      return _("Invalid address. It must start with https:// and have at most "
                                            "127 characters. Unencrypted http:// can be allowed only for "
                                            "another transcription service.");
    case SERVER_FORM_BAD_TOKEN:    return _("The token contains a space or an invalid character.");
    case SERVER_FORM_NEED_TOKEN:   return _("Enter the token. It is needed again after a change of the address "
                                            "or service, so that the old token is not sent to another server.");
    case SERVER_FORM_NOT_EDITABLE: return _("The portal cannot change server.txt. Edit it on the SD card.");
    case SERVER_FORM_TOO_LONG:     return _("server.txt would be too large. Edit it on the SD card.");
    case SERVER_FORM_NO_MEM:       return msg_no_memory();
    }
    return _("Unknown error.");
}

static esp_err_t server_get_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, msg_setup_mode());
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    page_t p;
    page_begin_nav(&p, req, _("Server"), PAGE_SETTINGS);
    send_back(&p, "/settings");

    const size_t cap = SERVER_TXT_MAX + 1;
    char *cfg = malloc(cap);
    if (cfg != NULL && !fs_replace_recover(SERVER_TXT)) {
        page_el(&p, "<div class=card>", server_pending_msg(), "</div>");
        free(cfg);
        return page_end(&p);
    }
    int n = (cfg != NULL) ? fs_read_all(SERVER_TXT, cfg, cap) : FS_READ_ERROR;
    if (n == FS_READ_MISSING) {
        n = 0;
    }
    if (cfg == NULL || n < 0 || !server_form_editable(cfg, (size_t)n)) {
        page_el(&p, "<div class=card>", _("The portal cannot change server.txt (no SD card, the file is "
                "larger than 2 kB or is not plain text without BOM). Edit it on the SD card."), "</div>");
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
    page_el(&p, ready ? "<span class=\"b ok\">" : "<span class=\"b wait\">",
            ready ? _("Configured") : _("Not configured"), "</span>");
    page_el(&p, "<label for=k>", _("Service"), "</label><select id=k name=provider><option value=inkscriptio");
    page_send(&p, openai ? "" : " selected");
    page_send(&p, ">InkScriptio</option><option value=openai");
    page_el(&p, openai ? " selected>" : ">", _("Another transcription service (OpenAI API)"),
            "</option></select>");
    page_el(&p, "<label for=u>", _("Address"), "</label>"
            "<input id=u name=url inputmode=url autocapitalize=off maxlength=127 "
            "placeholder=\"https://inkscriptio.example.com\" value=\"");
    page_text(&p, url);
    page_el(&p, "\"><label for=t>", _("Token"), has_token ? " <span class=\"b ok\">"
                                               : openai  ? " <span class=\"b mut\">"
                                                         : " <span class=\"b wait\">");
    // No maxlength: the browser would silently cut a longer token.
    page_el(&p, "", has_token ? _("Saved") : openai ? _("Not entered") : _("Missing"),
            "</span></label><input id=t name=token type=password autocomplete=new-password");
    page_send(&p, has_token ? " placeholder=\"&#8226;&#8226;&#8226;&#8226;&#8226;&#8226;"
                              "&#8226;&#8226;&#8226;&#8226;&#8226;&#8226;\"" : "");
    page_el(&p, "><p class=mut>",
            has_token ? _("The saved token is not shown for security reasons. Fill this in only to change the "
                          "token, address or service.")
            : openai  ? _("Another transcription service may not need a token.")
                      : _("Enter the token from InkScriptio."), "</p>");
    page_send(&p, "<label class=c><input type=checkbox name=allow_http value=1");
    page_el(&p, http ? " checked> " : "> ",
            _("Allow unencrypted http (only for another transcription service in the home network or VPN; "
              "recordings and the token then travel readable)"), "</label>");
    page_el(&p, "<button>", _("Save and restart"), "</button></form>");
    page_el(&p, "<p class=mut>",
            _("The token stays only in the device on the SD card (server.txt) and is sent only to the server "
              "entered above. The connection to this portal is not encrypted. Instead of using the form you "
              "can edit server.txt on the SD card in a computer."), "</p>");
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
        return msg_bad_form();
    }
    int r_h = form_field(body, len, "allow_http", http, sizeof(http));
    if (r_h == FORM_BAD) {
        return msg_bad_form();
    }
    f.allow_http = (r_h > 0 && strcmp(http, "1") == 0);
    if (form_field(body, len, "url", f.url, sizeof(f.url)) < 0) {
        return server_form_msg(SERVER_FORM_BAD_URL);
    }
    if (form_field(body, len, "token", f.token, sizeof(f.token)) < 0) {
        return _("The token is too long (at most 239 characters) or contains an invalid character.");
    }
    if (!gate_acquire()) {
        mbedtls_platform_zeroize(&f, sizeof(f));
        return msg_busy();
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
        err = server_pending_msg();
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
                err = msg_card_write();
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
        return page_error(req, "413 Content Too Large", msg_long_form());
    }
    char *body = malloc(SERVER_BODY_MAX + 1);
    if (body == NULL) {
        return page_error(req, "500 Internal Server Error", msg_no_memory());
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
        return send_error_page(req, _("Server"), err, "/server");
    }
    esp_err_t sent = send_message_page(req, msg_saved(), NULL);
    schedule_restart();
    return sent;
}

// ---------------- Recording types (types.txt) ----------------

static const char *types_form_msg(types_form_res_t r)
{
    switch (r) {
    case TYPES_FORM_OK:        return NULL;
    case TYPES_FORM_NO_CHANGE: return _("Nothing has changed, the saved types still apply. "
                                        "The device will not restart.");
    case TYPES_FORM_BAD:       return msg_bad_form();
    case TYPES_FORM_BAD_NAME:  return _("The name must have 1 to 16 characters: letters without accents, "
                                        "digits, space, - and _.");
    case TYPES_FORM_DUP_NAME:  return _("Two types have the same name.");
    case TYPES_FORM_EMPTY:     return _("At least one type must remain.");
    case TYPES_FORM_STALE:     return _("The list of types has changed in the meantime. Load the page again.");
    }
    return _("Unknown error.");
}

static esp_err_t types_get_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, msg_setup_mode());
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    const types_cfg_t *c = svc_types_cfg();
    page_t p;
    page_begin_nav(&p, req, _("Recording types"), PAGE_SETTINGS);
    send_back(&p, "/settings");
    if (svc_types_damaged()) {
        page_el(&p, "<div class=card>", _("The list of types on the SD card is damaged. The default types "
                "apply, saving replaces it."), "</div>");
    }
    char line[256];
    snprintf(line, sizeof(line), "<form method=POST action=/types><input type=hidden name=rev "
             "value=%08lx>", (unsigned long)types_rev(c));
    page_send(&p, line);
    for (int i = 0; i < TYPES_MAX; i++) {
        const rec_type_t *t = (i < c->n) ? &c->t[i] : NULL;
        snprintf(line, sizeof(line), "<div class='card row'><input type=hidden name=id%d value=%u>"
                 "<div><label for=n%d>", i, t != NULL ? t->id : 0u, i);
        page_el(&p, line, t != NULL ? _("Name") : _("New type"), "</label>");
        snprintf(line, sizeof(line), "<input id=n%d name=name%d maxlength=16 value=\"", i, i);
        page_el(&p, line, t != NULL ? t->name : "", "\">");
        snprintf(line, sizeof(line), "<label class=c><input type=checkbox name=keep%d value=1%s> ", i,
                 t != NULL && t->keep ? " checked" : "");
        page_el(&p, line, _("Keep the audio on the server"), "</label></div>");
        if (t != NULL) {
            // The script replaces the checkbox with a button, the form stays the same.
            snprintf(line, sizeof(line), "<label class=c><input type=checkbox name=del%d value=1> ", i);
            page_el(&p, line, _("Delete the type"), "</label>");
            page_el(&p, "<p hidden><b></b><br>", _("Will be deleted when you save."), "</p>");
            page_el(&p, "<button type=button class='q del' hidden data-u=\"", _("Undo"), "\">");
            page_el(&p, "", _("Delete the type"), "</button>");
        }
        page_send(&p, "</div>");
    }
    // Without JavaScript all rows stay visible and the button hidden.
    page_el(&p, "<button type=button class=q id=add hidden>+ ", _("Add a type"), "</button>");
    snprintf(line, sizeof(line), "<script>(function(){var r=document.querySelectorAll('.row'),n=%d,"
             "b=document.getElementById('add');", c->n);
    page_send(&p, line);
    page_send(&p, "function s(){r.forEach(function(e,i){e.hidden=i>=n});b.hidden=n>=r.length}"
                  "b.onclick=function(){n++;s();r[n-1].querySelector('[maxlength]').focus()};s();");
    page_send(&p, "document.querySelectorAll('.del').forEach(function(d){var e=d.parentNode,t=d.textContent,"
                  "c=e.querySelector('[name^=del]'),m=e.querySelector('p');"
                  "function u(){var x=c.checked;e.querySelector('div').hidden=x;m.hidden=!x;"
                  "m.firstChild.textContent=e.querySelector('[maxlength]').value;"
                  "d.textContent=x?d.dataset.u:t}"
                  "c.parentNode.hidden=true;d.hidden=false;d.onclick=function(){c.checked=!c.checked;u()};u()})"
                  "})()</script>");
    page_el(&p, "<p class=mut>", svc_inkscriptio_provider() == SVC_PROVIDER_OPENAI
        ? _("Another transcription service does not use tags or deletion.")
        : _("The name of the type is sent to the server as a tag. If the audio is not kept, the server "
            "deletes it after a successful transcription."), "</p>");
    page_el(&p, "<p class=mut>",
            _("The audio on the SD card always stays. The change applies to new recordings. Deleting a type "
              "deletes no recording, the type only disappears from the list on the display. In the portal "
              "such recordings are under Other."), "</p>");
    page_el(&p, "<button>", _("Save and restart"), "</button></form>");
    return page_end(&p);
}

// NULL = saved, else the text of the error (nothing has changed).
static const char *types_apply(const char *body, size_t len)
{
    types_cfg_t c;
    types_form_res_t r = types_form_apply(svc_types_cfg(), body, len, &c);
    if (r == TYPES_FORM_NO_CHANGE && svc_types_damaged()) {
        r = TYPES_FORM_OK;      // replaces the damaged file
    }
    if (r != TYPES_FORM_OK) {
        return types_form_msg(r);
    }
    if (!gate_acquire()) {
        return msg_busy();
    }
    if (!svc_types_save(&c)) {
        gate_release();
        return msg_card_write();
    }
    ESP_LOGI(TAG, "types: saved, restart");
    return NULL;
}

static esp_err_t types_post_handler(httpd_req_t *req)
{
    esp_err_t ret;
    if (!form_post_allowed(req, &ret)) {
        return ret;
    }
    size_t total = req->content_len;
    if (total > TYPES_BODY_MAX) {
        return page_error(req, "413 Content Too Large", msg_long_form());
    }
    char *body = malloc(TYPES_BODY_MAX + 1);
    if (body == NULL) {
        return page_error(req, "500 Internal Server Error", msg_no_memory());
    }
    size_t received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, body + received, total - received);
        if (r <= 0) {
            free(body);
            return ESP_FAIL;
        }
        received += (size_t)r;
    }
    body[received] = '\0';
    const char *err = types_apply(body, received);
    free(body);
    if (err != NULL) {
        return send_error_page(req, _("Recording types"), err, "/types");
    }
    esp_err_t sent = send_message_page(req, msg_saved(), NULL);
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
            return send_403(req, msg_origin());
        }
    }
    // 640 B: SSID(32) + heslo(64) po URL-encode (%xx = 3 B/znak) se do 255 nevejde.
    char buf[640];
    int total = req->content_len;
    if (total >= (int)sizeof(buf)) {
        // Delsi telo by se parsovalo jen zcasti (pole za hranici by vypadalo jako
        // chybejici). Platny formular se sem vejde vzdy.
        return page_error(req, "400 Bad Request", msg_long_form());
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
        return send_message_page(req, msg_bad_form(), "/");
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
        return send_message_page(req, _("Invalid character in the network name or password."), "/");
    }
    if (e_ssid != ESP_OK || strlen(ssid) == 0) {
        return send_message_page(req, _("The network name is missing or too long."), "/");
    }
    if ((e_pass != ESP_OK && e_pass != ESP_ERR_NOT_FOUND) ||
        strlen(ssid) > 32 || strlen(pass) > 64) {
        return send_message_page(req, _("The network name or password is too long."), "/");
    }
    // 64 znaku = WPA klic zapsany hexadecimalne (driver jinou 64znakovou hodnotu neprijme).
    if (strlen(pass) == 64 && strspn(pass, "0123456789abcdefABCDEF") != 64) {
        return send_message_page(req, _("The password can have at most 63 characters "
                                        "(64 only as a hexadecimal key)."), "/");
    }

    if (!gate_acquire()) {
        return send_message_page(req, msg_busy(), "/");
    }
    esp_err_t err = creds_save(ssid, pass);
    if (err != ESP_OK) {
        gate_release();
        // Neresetuj - jinak by uzivatel skoncil v nekonecne provisioning smycce.
        ESP_LOGE(TAG, "creds_save failed: %s", esp_err_to_name(err));
        return send_message_page(req, msg_nvs_write(), "/");
    }
    ESP_LOGI(TAG, "credentials saved for '%s', restarting", ssid);
    // Restart se planuje i kdyz odeslani stranky selze (credentials uz jsou ulozene).
    esp_err_t sent = send_message_page(req, msg_saved(), NULL);
    schedule_restart();
    return sent;
}

// Home page "Zmenit WiFi" -> smaz credentials a restartuj (nabootuje do portalu).
static esp_err_t reconfig_post_handler(httpd_req_t *req)
{
    if (s_state == SVC_WIFI_PROVISIONING) {
        return send_403(req, msg_setup_mode());
    }
    if (!auth_ok(req)) {
        return send_401(req);
    }
    if (!same_origin(req)) {
        return send_403(req, msg_origin());
    }
    if (!gate_acquire()) {
        return send_message_page(req, msg_busy(), "/");
    }
    if (svc_wifi_clear_credentials() != ESP_OK) {
        gate_release();
        return send_message_page(req, _("Deleting the network from the device memory failed."), "/");
    }
    ESP_LOGI(TAG, "reconfig requested, clearing WiFi + restart");
    esp_err_t sent = send_message_page(req,
        _("The saved network is deleted, the device restarts into setup mode. "
          "If there is a wifi.txt on the SD card, it is used again at start."), NULL);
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
    page_begin_nav(&p, req, _("Change Wi-Fi"), PAGE_SETTINGS);
    send_back(&p, "/settings");
    page_send(&p, "<p class=mut>");
    page_textf(&p, _("After saving, the device restarts and connects to the chosen network. If that fails "
                     "(wrong password, network out of range), it starts setup mode - the network %s."),
               SVC_WIFI_AP_SSID);
    page_send(&p, "</p>");
    if (access(SVC_WIFI_CONFIG_FILE, F_OK) == 0) {
        page_el(&p, "<p class=mut><b>", _("Note:"), "</b> ");
        page_el(&p, "", _("there is a wifi.txt on the SD card - at start its network goes before the one "
                          "saved here."), "</p>");
    }
    send_wifi_form(&p);
    // Potvrzeni bez JS: tlacitko je az v rozbalenem <details>.
    page_el(&p, "<details class=card><summary>", _("Only delete the saved network"), "</summary>");
    page_el(&p, "<p class=mut>", _("Deletes the saved network and restarts the device into setup mode."),
            "</p><form method=POST action=/reconfig>");
    page_el(&p, "<button class=sec>", _("Delete the network and restart"), "</button></form></details>");
    return page_end(&p);
}

// ---------------- Unknown addresses and captive portal ----------------

// An unknown address, or the address of a form opened as a page. In setup mode
// it is the connection test of a phone or computer
// (captive.apple.com/hotspot-detect.html, /generate_204...): the redirect tells
// it that there is a sign-in page and the system opens the portal by itself.
static esp_err_t unknown_page_handler(httpd_req_t *req, httpd_err_code_t err)
{
    if (s_state != SVC_WIFI_PROVISIONING) {
        page_error(req, err == HTTPD_405_METHOD_NOT_ALLOWED ? "405 Method Not Allowed" : "404 Not Found",
                   _("The page does not exist."));
        return req->content_len == 0 ? ESP_OK : ESP_FAIL;       // a body stays unread
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_send(req, "http://192.168.4.1/", HTTPD_RESP_USE_STRLEN);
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
    s_httpd_failed = true;
    // Kdyz registraci adresy dojde pamet, necha ESP-IDF v tabulce neplatny
    // ukazatel a server pak nejde ani bezpecne zastavit -> radeji nespoustet.
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < HTTPD_MIN_HEAP) {
        ESP_LOGE(TAG, "web portal: malo pameti");
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 24;
    // Sockets are shared with uploads, DNS, time and the audio server (see
    // CONFIG_LWIP_MAX_SOCKETS); an idle browser connection gives way to a new one.
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 8192;   // root handler ma na stacku ~1,6 kB scan bufferu
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        s_httpd = NULL;
        return;
    }
    static const httpd_uri_t all[] = {
        { .uri = "/",         .method = HTTP_GET,  .handler = root_get_handler },
        { .uri = "/save",     .method = HTTP_POST, .handler = save_post_handler },
        { .uri = "/lang",     .method = HTTP_POST, .handler = lang_post_handler },
        { .uri = "/reconfig", .method = HTTP_POST, .handler = reconfig_post_handler },
        { .uri = "/settings", .method = HTTP_GET,  .handler = settings_get_handler },
        { .uri = "/settings", .method = HTTP_POST, .handler = settings_post_handler },
        { .uri = "/wifi",     .method = HTTP_GET,  .handler = wifi_get_handler },
        { .uri = "/server",   .method = HTTP_GET,  .handler = server_get_handler },
        { .uri = "/server",   .method = HTTP_POST, .handler = server_post_handler },
        { .uri = "/types",    .method = HTTP_GET,  .handler = types_get_handler },
        { .uri = "/types",    .method = HTTP_POST, .handler = types_post_handler },
    };
    esp_err_t err = ESP_OK;
    for (size_t i = 0; err == ESP_OK && i < sizeof(all) / sizeof(all[0]); i++) {
        err = httpd_register_uri_handler(s_httpd, &all[i]);
    }
    if (err == ESP_OK && s_portal_ext != NULL) {
        err = s_portal_ext(s_httpd);
    }
    if (err != ESP_OK) {
        // Portal bez casti stranek by tise nefungoval -> nespustit vubec.
        ESP_LOGE(TAG, "web portal: registrace adresy selhala (%s)", esp_err_to_name(err));
        if (err == ESP_ERR_HTTPD_ALLOC_MEM) {
            if (gate_acquire()) {       // zastavit server nejde -> cisty start
                schedule_restart();
            }
        } else if (httpd_stop(s_httpd) == ESP_OK) {
            s_httpd = NULL;
        }
        return;
    }
    // Without these the server answers in its own English words.
    httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, unknown_page_handler);
    httpd_register_err_handler(s_httpd, HTTPD_405_METHOD_NOT_ALLOWED, unknown_page_handler);
    s_httpd_failed = false;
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
        if (s_httpd != NULL && !s_httpd_failed && s_portal_started != NULL) {
            s_portal_started();
        }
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

// Upload and playback overlap, so power save returns only when neither needs the
// radio. The lock keeps the last driver call in step with the last change.
static esp_err_t power_save_need(unsigned who, bool on)
{
    static unsigned needs = 0;
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;   // driver not running yet
    }
    xSemaphoreTake(s_ps_lock, portMAX_DELAY);
    needs = on ? (needs | who) : (needs & ~who);
    esp_err_t r = esp_wifi_set_ps(needs != 0 ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
    xSemaphoreGive(s_ps_lock);
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_set_ps(%d) failed: %s", on, esp_err_to_name(r));
    }
    return r;
}

esp_err_t svc_wifi_set_high_throughput(bool on)
{
    return power_save_need(1, on);
}

esp_err_t svc_wifi_set_audio_throughput(bool on)
{
    return power_save_need(2, on);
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

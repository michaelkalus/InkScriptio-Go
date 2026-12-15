#include "svc_wifi.h"

#include <string.h>
#include <strings.h>   // strcasecmp, strncasecmp
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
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
    strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);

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

static void urldecode(char *s)
{
    char *d = s;
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            int hi = hex_val(s[1]);
            int lo = hex_val(s[2]);
            if (hi >= 0 && lo >= 0) {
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

static esp_err_t recordings_get_handler(httpd_req_t *req)
{
    if (!auth_ok(req)) {
        return send_401(req);
    }
    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req,
        "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Nahravky</title></head><body><h2>Nahravky</h2><ul>");

    DIR *d = opendir("/sdcard");
    if (d != NULL) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            size_t L = strlen(e->d_name);
            // FAT kratke nazvy jsou velkymi pismeny (REC_0001.WAV) -> case-insensitive
            if (L > 4 && strcasecmp(e->d_name + L - 4, ".wav") == 0) {
                char path[300];
                snprintf(path, sizeof(path), "/sdcard/%s", e->d_name);
                struct stat st;
                long kb = (stat(path, &st) == 0) ? (long)(st.st_size / 1024) : 0;

                // Odpovidajici .txt (prepis hotov)?
                char txtname[300];
                strlcpy(txtname, e->d_name, sizeof(txtname));
                size_t tl = strlen(txtname);
                if (tl > 4) {
                    strcpy(txtname + tl - 4, ".txt");
                }
                char txtpath[320];
                snprintf(txtpath, sizeof(txtpath), "/sdcard/%s", txtname);
                struct stat tst;
                bool done = (stat(txtpath, &tst) == 0);

                // Odpovidajici .err (prepis selhal, dale se nezkousi)?
                char errname[300];
                strlcpy(errname, e->d_name, sizeof(errname));
                size_t el = strlen(errname);
                if (el > 4) {
                    strcpy(errname + el - 4, ".err");
                }
                char errpath[320];
                snprintf(errpath, sizeof(errpath), "/sdcard/%s", errname);
                struct stat est;
                bool failed = (!done && stat(errpath, &est) == 0);
                bool on_web = failed && err_is_duplicate(errpath);

                char line[1024];
                if (done) {
                    snprintf(line, sizeof(line),
                             "<li><a href=\"/rec?f=%s\">%s</a> (%ld kB) &mdash; "
                             "<a href=\"/rec?f=%s\">prepis</a></li>",
                             e->d_name, e->d_name, kb, txtname);
                } else if (on_web) {
                    snprintf(line, sizeof(line),
                             "<li><a href=\"/rec?f=%s\">%s</a> (%ld kB) &mdash; "
                             "<i>prepis je na webu</i></li>",
                             e->d_name, e->d_name, kb);
                } else if (failed) {
                    snprintf(line, sizeof(line),
                             "<li><a href=\"/rec?f=%s\">%s</a> (%ld kB) &mdash; "
                             "<i>prepis selhal</i></li>",
                             e->d_name, e->d_name, kb);
                } else {
                    snprintf(line, sizeof(line),
                             "<li><a href=\"/rec?f=%s\">%s</a> (%ld kB) &mdash; "
                             "<i>ceka na prepis</i></li>",
                             e->d_name, e->d_name, kb);
                }
                httpd_resp_sendstr_chunk(req, line);
            }
        }
        closedir(d);
    }
    httpd_resp_sendstr_chunk(req, "</ul><p><a href=/>Zpet</a></p></body></html>");
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

// Portal smi servirovat jen nahravky/prepisy: prefix rec_/task_ + pripona
// .wav/.txt/.err (case-insensitive). Chrani config tajemstvi pred stazenim
// (server.txt = InkScriptio token, wifi.txt = WiFi heslo, device.txt = heslo portalu).
static bool portal_file_allowed(const char *fname)
{
    if (fname == NULL) {
        return false;
    }
    bool prefix_ok = (strncasecmp(fname, "rec_", 4) == 0) ||
                     (strncasecmp(fname, "task_", 5) == 0);
    if (!prefix_ok) {
        return false;
    }
    const char *ext = strrchr(fname, '.');
    if (ext == NULL) {
        return false;
    }
    return strcasecmp(ext, ".wav") == 0 ||
           strcasecmp(ext, ".txt") == 0 ||
           strcasecmp(ext, ".err") == 0;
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
    httpd_resp_set_type(req, "text/html");

    // Pripojeno k WiFi (STA) -> home page (pod zamkem).
    if (s_state != SVC_WIFI_PROVISIONING) {
        if (!auth_ok(req)) {
            return send_401(req);
        }
        char ip[16] = "?";
        svc_wifi_get_ip(ip, sizeof(ip));
        httpd_resp_sendstr_chunk(req,
            "<!DOCTYPE html><html><head><meta charset=utf-8>"
            "<meta name=viewport content='width=device-width,initial-scale=1'>"
            "<title>AI-NOTER</title></head><body><h2>AI-NOTER</h2>"
            "Pripojeno k WiFi.<br>IP: ");
        httpd_resp_sendstr_chunk(req, ip);
        httpd_resp_sendstr_chunk(req,
            "<p><a href=/recordings>Nahravky a prepisy</a></p>"
            "<form method=POST action=/reconfig>"
            "<button>Zmenit WiFi</button></form>"
            "</body></html>");
        httpd_resp_sendstr_chunk(req, NULL);
        return ESP_OK;
    }

    // Provisioning (AP) -> scan okolnich siti + setup formular.
    httpd_resp_sendstr_chunk(req,
        "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>AI-NOTER setup</title></head><body>"
        "<h2>AI-NOTER WiFi</h2>"
        "<form method=POST action=/save>"
        "Sit (vyber nebo dopis):<br>"
        "<input name=ssid list=nets autocomplete=off><br>"
        "<datalist id=nets>");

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
                // Preskoc prazdne a SSID s uvozovkou (rozbila by HTML atribut).
                if (recs[i].ssid[0] == '\0' || strchr((char *)recs[i].ssid, '"')) {
                    continue;
                }
                httpd_resp_sendstr_chunk(req, "<option value=\"");
                httpd_resp_sendstr_chunk(req, (const char *)recs[i].ssid);
                httpd_resp_sendstr_chunk(req, "\">");
            }
        }
    }

    httpd_resp_sendstr_chunk(req,
        "</datalist><br>"
        "Heslo:<br><input id=pw name=pass type=password><br>"
        "<label><input type=checkbox "
        "onclick=\"document.getElementById('pw').type=this.checked?'text':'password'\">"
        " Zobrazit heslo</label><br><br>"
        "<button>Ulozit</button></form></body></html>");
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

static void restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t save_post_handler(httpd_req_t *req)
{
    // 640 B: SSID(32) + heslo(63) po URL-encode (%xx = 3 B/znak) se do 255 nevejde.
    char buf[640];
    int total = req->content_len;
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

    char ssid[33] = {0};
    char pass[65] = {0};
    httpd_query_key_value(buf, "ssid", ssid, sizeof(ssid));
    httpd_query_key_value(buf, "pass", pass, sizeof(pass));
    urldecode(ssid);
    urldecode(pass);

    if (strlen(ssid) == 0) {
        httpd_resp_send(req, "<html><body>SSID chybi.</body></html>", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

    esp_err_t err = creds_save(ssid, pass);
    if (err != ESP_OK) {
        // Neresetuj - jinak by uzivatel skoncil v nekonecne provisioning smycce.
        ESP_LOGE(TAG, "creds_save failed: %s", esp_err_to_name(err));
        httpd_resp_send(req, "<html><body>Chyba ulozeni (NVS). Zkuste znovu.</body></html>",
                        HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }
    ESP_LOGI(TAG, "credentials saved for '%s', restarting", ssid);
    httpd_resp_send(req, "<html><body>Ulozeno. Zarizeni se restartuje...</body></html>",
                    HTTPD_RESP_USE_STRLEN);
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

// Home page "Zmenit WiFi" -> smaz credentials a restartuj (nabootuje do portalu).
static esp_err_t reconfig_post_handler(httpd_req_t *req)
{
    if (!auth_ok(req)) {
        return send_401(req);
    }
    svc_wifi_clear_credentials();
    ESP_LOGI(TAG, "reconfig requested, clearing WiFi + restart");
    httpd_resp_send(req, "<html><body>WiFi vymazana. Zarizeni se restartuje do setup rezimu...</body></html>",
                    HTTPD_RESP_USE_STRLEN);
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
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

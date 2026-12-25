// svc_wifi - WiFi manager (STA + provisioning pres SoftAP web portal)
//
// Pri startu se pokusi pripojit z credentials ulozenych v NVS. Pokud nejsou
// nebo se pripojeni nepodari, rozjede AP "InkScriptio-Go-Setup" + web formular na
// http://192.168.4.1 pro zadani SSID/hesla (ulozi do NVS, restartuje).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_http_server.h"

// Konfiguracni soubor na SD karte (prepise credentials z NVS).
#define SVC_WIFI_CONFIG_FILE   "/sdcard/wifi.txt"

// SoftAP provisioning portal - nazev site (WPA2). Heslo site je heslo zarizeni
// (pro kazdy kus jine), viz svc_wifi_portal_info().
#define SVC_WIFI_AP_SSID       "InkScriptio-Go-Setup"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SVC_WIFI_DISCONNECTED = 0,
    SVC_WIFI_CONNECTING,
    SVC_WIFI_CONNECTED,
    SVC_WIFI_PROVISIONING,
} svc_wifi_state_t;

// Inicializace netif/wifi/event loop. Vyzaduje predem inicializovane NVS.
esp_err_t svc_wifi_init(void);

// Pokus o pripojeni z NVS; pri absenci credentials spusti provisioning portal.
esp_err_t svc_wifi_start(void);

// Vynucene spusteni SoftAP config portalu.
esp_err_t svc_wifi_start_portal(void);

// Smazani ulozenych credentials (vynuti provisioning pri dalsim startu).
esp_err_t svc_wifi_clear_credentials(void);

bool svc_wifi_is_connected(void);
svc_wifi_state_t svc_wifi_state(void);

// Vynuti reconnect po ztrate spojeni (napr. z tlacitka/menu). Po vycerpani
// automatickych reconnect pokusu (WIFI_RECONNECT_MAX) zustava zarizeni offline;
// tato funkce spusti dalsi pokus. Vraci ESP_ERR_INVALID_STATE v portal rezimu
// nebo pred prvnim pripojenim.
esp_err_t svc_wifi_reconnect(void);

// Vykonny rezim radia pro objemny prenos (upload nahravky). true = vypne WiFi
// power save (WIFI_PS_NONE) - modem sleep jinak brzdi TCP (zpozdene ACK/odesilani),
// false = zpet na default (WIFI_PS_MIN_MODEM). Volat v paru kolem prenosu.
// Pred startem driveru vraci ESP_ERR_INVALID_STATE (nic nemeni).
esp_err_t svc_wifi_set_high_throughput(bool on);
// The same for sending a recording to the browser; independent of the upload.
esp_err_t svc_wifi_set_audio_throughput(bool on);

// Aktualni IP zarizeni (STA po pripojeni, nebo 192.168.4.1 v portal rezimu).
// Vraci ESP_OK a naplni buf (napr. "192.168.1.42"), jinak chybu.
esp_err_t svc_wifi_get_ip(char *buf, size_t len);

// Heslo zarizeni: nacte z NVS, pri prvnim spusteni vygeneruje a ulozi.
// VOLAT PRI BOOTU hned po inicializaci NVS a PRED inicializaci ADC (baterie),
// I2S (audio) a WiFi - pri generovani docasne zapina vnitrni zdroj entropie
// (bootloader_random), ktery s nimi koliduje. Opakovane volani nic nedela.
// Heslo vznika JEN tady: bez tohoto volani se sit nastaveni nespusti a do
// portalu se da prihlasit jen vlastnim heslem. Prvni spusteni trva o ~70 ms dele.
void svc_wifi_device_pass_init(void);

// Co ma displej ukazat o portalu (konzistentni kopie, bez zamku: heslo
// zarizeni se po bootu nemeni).
typedef enum {
    SVC_WIFI_PORTAL_NO_NET = 0,   // bez site / portal jeste nebezi
    SVC_WIFI_PORTAL_SETUP,        // sit nastaveni (AP): pass = heslo site
    SVC_WIFI_PORTAL_RUNNING,      // portal bezi v domaci siti
    SVC_WIFI_PORTAL_OFF,          // device.txt: web_portal=off
    SVC_WIFI_PORTAL_LOCKED,       // nastaveni neni duveryhodne (viz set_web_locked)
    SVC_WIFI_PORTAL_ERROR,        // web server se nepodarilo spustit
} svc_wifi_portal_mode_t;

typedef struct {
    svc_wifi_portal_mode_t mode;
    char ip[16];
    char pass[16];   // heslo k zobrazeni; "" kdyz plati vlastni heslo nebo neni co ukazat
    bool custom;     // RUNNING: plati vlastni heslo z device.txt (na displeji se neukazuje)
} svc_wifi_portal_info_t;
void svc_wifi_portal_info(svc_wifi_portal_info_t *out);

// Kdy byl portal naposledy pouzit (sekundy od startu, 0 = nikdy). Pocitaji se jen
// prihlasene pozadavky a cokoli v rezimu nastaveni.
uint32_t svc_wifi_portal_last_use_s(void);
// Zapsat pouziti ted (dlouhe stahovani, aby zarizeni mezitim neusnulo).
void svc_wifi_portal_used(void);

// true = STA web portal se nespusti (nastaveni z device.txt neni duveryhodne).
// Volat pred svc_wifi_start(). Setup AP portal tim neni dotcen.
void svc_wifi_set_web_locked(bool locked);

// Brana restartu pro web portal (zmena nastaveni / WiFi konci restartem).
// acquire: zarezervuj restart - zakaz novou nahravku a uspani, pockej na klid
// workeru; vrat false, kdyz je zarizeni zaneprazdnene (pak se nic nemeni).
// Po true drzi portal rezervaci az do restartu, nebo ji vrati pres release.
// Volat pred svc_wifi_start(). Bez registrace portal restartuje bez cekani.
void svc_wifi_set_restart_gate(bool (*acquire)(void), void (*release)(void));

// Dalsi stranky portalu: reg zaregistruje svoje adresy na prave spusteny server
// (chyba = portal se nespusti). Volat pred svc_wifi_start().
// started: called once the portal runs in STA mode, never in setup mode.
void svc_wifi_set_portal_ext(esp_err_t (*reg)(httpd_handle_t), void (*started)(void));

// Pro handlery techto stranek. guard: false = pozadavek uz dostal odpoved 401
// (heslo) nebo 403 (rezim nastaveni, kde portal heslo nema) - handler vrati ESP_OK.
bool svc_wifi_portal_guard(httpd_req_t *req);
// Zmenovy pozadavek prisel z vlastni stranky portalu (Origin/Referer).
// Volat pred prvnim odeslanym kusem odpovedi.
bool svc_wifi_portal_same_origin(httpd_req_t *req);
// Mazani jen s heslem, ktere nezna kazdy (ne prazdne ani drivejsi vychozi).
bool svc_wifi_portal_delete_enabled(void);
// Na karte neni server.txt: portal nabidne jeho nastaveni.
bool svc_wifi_portal_server_missing(void);

#ifdef __cplusplus
}
#endif

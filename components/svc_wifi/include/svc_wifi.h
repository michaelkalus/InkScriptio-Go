// svc_wifi - WiFi manager (STA + provisioning pres SoftAP web portal)
//
// Pri startu se pokusi pripojit z credentials ulozenych v NVS. Pokud nejsou
// nebo se pripojeni nepodari, rozjede AP "InkScriptio-Go-Setup" + web formular na
// http://192.168.4.1 pro zadani SSID/hesla (ulozi do NVS, restartuje).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

// Vychozi credentials pro prvni pripojeni (viz manual / documentation.md).
// Uzivatel vytvori hotspot s timto nazvem a heslem a zarizeni se pripoji.
// Lze prepsat souborem /sdcard/wifi.txt nebo pres SoftAP portal.
#define SVC_WIFI_DEFAULT_SSID  "ainoter"
#define SVC_WIFI_DEFAULT_PASS  "ainoter123"

// Konfiguracni soubor na SD karte (prepise vychozi/NVS credentials).
#define SVC_WIFI_CONFIG_FILE   "/sdcard/wifi.txt"

// SoftAP provisioning portal - nazev a heslo (WPA2, min 8 znaku).
// Zobrazuje se na displeji v setup rezimu, at je uzivatel vidi.
#define SVC_WIFI_AP_SSID       "InkScriptio-Go-Setup"
#define SVC_WIFI_AP_PASS       "noter1234"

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

// Aktualni IP zarizeni (STA po pripojeni, nebo 192.168.4.1 v portal rezimu).
// Vraci ESP_OK a naplni buf (napr. "192.168.1.42"), jinak chybu.
esp_err_t svc_wifi_get_ip(char *buf, size_t len);

// true = STA web portal se nespusti (nastaveni z device.txt neni duveryhodne).
// Volat pred svc_wifi_start(). Setup AP portal tim neni dotcen.
void svc_wifi_set_web_locked(bool locked);

// Brana restartu pro web portal (zmena nastaveni / WiFi konci restartem).
// acquire: zarezervuj restart - zakaz novou nahravku a uspani, pockej na klid
// workeru; vrat false, kdyz je zarizeni zaneprazdnene (pak se nic nemeni).
// Po true drzi portal rezervaci az do restartu, nebo ji vrati pres release.
// Volat pred svc_wifi_start(). Bez registrace portal restartuje bez cekani.
void svc_wifi_set_restart_gate(bool (*acquire)(void), void (*release)(void));

#ifdef __cplusplus
}
#endif

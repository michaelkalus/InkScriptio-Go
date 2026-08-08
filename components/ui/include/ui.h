// ui - LVGL UI vrstva (staveji na esp_lvgl_port nad hal_display panelem)
//
// Phase 0: jednoduchy status screen (titulek, WiFi/IP, baterie, indikace
// nahravani). Obrazovky pro meeting/notes rezim pribudou v Phase 1/3.
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace LVGL portu + status obrazovky (po hal_display_init()).
// left_handed = true -> tlacitka vlevo (levak), false -> vpravo (pravak).
esp_err_t ui_init(bool left_handed);

// Aktualizace status radku (thread-safe, bere si LVGL lock).
// portal=true -> setup rezim: zobrazi SSID/heslo/IP portalu (ap_ssid/ap_pass).
void ui_set_status(bool connected, bool portal, const char *ip,
                   const char *ap_ssid, const char *ap_pass,
                   int battery_pct, bool charging);

// Indikace nahravani (zobrazi "REC m:ss"; recording=false skryje).
void ui_show_recording(bool recording, uint32_t seconds);

// Stavovy text uprostred (napr. "UPLOAD", "PREPIS", "HOTOVO"). "" skryje.
void ui_set_activity(const char *text);

// Pocet nahravek cekajicich na prepis (fronta). 0 skryje.
void ui_set_pending(int n);

// Titulek aktualniho rezimu (napr. "MEETING"/"UKOLY"). Volat pri bootu a po
// kazdem uspesnem prepnuti rezimu (B-double, viz main.c).
void ui_set_mode_label(const char *txt);

#ifdef __cplusplus
}
#endif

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
esp_err_t ui_init(void);

// Aktualizace status radku (thread-safe, bere si LVGL lock).
void ui_set_status(bool wifi_connected, const char *ip, int battery_pct, bool charging);

// Indikace nahravani.
void ui_show_recording(bool recording);

#ifdef __cplusplus
}
#endif

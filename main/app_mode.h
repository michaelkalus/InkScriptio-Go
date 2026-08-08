// app_mode.h - rezim zarizeni (MEETING / UKOLY)
//
// Perzistentni v NVS (namespace "ainoter", klic "mode"). Vychozi (chybejici
// klic / hodnota 0) je MEETING. Prepnuti dvojklikem tlacitka B - viz main.c
// on_button() a sec. 11 designu.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_MODE_MEETING = 0,
    APP_MODE_TASKS   = 1,
} app_mode_t;

#ifdef __cplusplus
}
#endif

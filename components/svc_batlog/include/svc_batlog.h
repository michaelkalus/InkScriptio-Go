// svc_batlog - prubeh napeti baterie behem nahravani do /sdcard/battery.csv.
// Procenta na displeji jsou jen po stupnich; tady jsou milivolty.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void svc_batlog_init(void);

// Zacatek nahravky. Jen si zapamatuje jmeno, na kartu nesaha.
void svc_batlog_start(const char *wav_path);

// Volat kazde ~2 s mimo nahravaci task (zvuk ma v DMA jen ~90 ms rezervu).
// Zapise radek na zacatku a pak kazdou minutu.
void svc_batlog_sample(float volts, bool charging, bool screen_off);

// Konec nahravky: pocka na rozepsany radek a zapise posledni. Volat, dokud je
// jeste zakazane usnuti a restart.
void svc_batlog_stop(void);

#ifdef __cplusplus
}
#endif

// svc_screen - podsviceni displeje: pri nahravani i pri necinnosti po chvili
// zhasne, tlacitko, konec nahravky nebo upozorneni ho rozsviti. Volatelne z libovolneho tasku.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Rozsviti displej (po ui_init, aby nesvitil sum z GRAM). Doby do zhasnuti pri
// nahravani a pri necinnosti v sekundach, 0 = nezhasinat.
void svc_screen_init(int rec_off_s, int idle_off_s);

void svc_screen_rec_start(void);
void svc_screen_rec_stop(void);

// Volat pravidelne. hold = na displeji je neco, co ma zustat videt (nastaveni
// WiFi, QR kod); pri nahravani se nebere v uvahu.
void svc_screen_tick(bool hold);

// true = stisk jen rozsvitil zhasnuty displej, dal ho nezpracovavat.
bool svc_screen_button(bool is_stop);

// Upozorneni: rozsvitit na obvyklou dobu.
void svc_screen_wake(void);

bool svc_screen_is_off(void);

#ifdef __cplusplus
}
#endif

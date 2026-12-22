// svc_screen - podsviceni displeje: behem nahravani po chvili zhasne,
// tlacitko nebo konec nahravky ho rozsviti. Volatelne z libovolneho tasku.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Rozsviti displej (po ui_init, aby nesvitil sum z GRAM).
void svc_screen_init(void);

void svc_screen_rec_start(void);
void svc_screen_rec_stop(void);

// Volat pravidelne behem nahravani.
void svc_screen_tick(void);

// true = stisk jen rozsvitil zhasnuty displej, dal ho nezpracovavat.
bool svc_screen_button(bool is_stop);

// Upozorneni behem nahravani: rozsvitit na obvyklou dobu.
void svc_screen_wake(void);

bool svc_screen_is_off(void);

#ifdef __cplusplus
}
#endif

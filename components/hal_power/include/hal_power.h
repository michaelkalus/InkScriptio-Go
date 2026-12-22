// hal_power - mereni baterie a rizeni napajeni
//
// Piny (overeno z Waveshare BSP):
//   GPIO1  = ADC napeti baterie (ADC1_CH0, delic 1:3, atten 12 dB)
//   GPIO2  = enable mericiho delice (musi byt HIGH pro mereni)
//   GPIO3  = charging status (aktivni v nule)
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#define HAL_POWER_PIN_BAT_ADC    1
#define HAL_POWER_PIN_BAT_EN     2
#define HAL_POWER_PIN_CHARGING   3

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace ADC, enable pinu a charging vstupu.
esp_err_t hal_power_init(void);

// Napeti baterie ve voltech (0 pri chybe/neinicializovano).
float hal_power_battery_voltage(void);

// Odhad stavu nabiti 0-100 % (schodovite prahy).
int hal_power_battery_percent(void);

// True pokud probiha nabijeni.
bool hal_power_is_charging(void);

// Zapnuti/vypnuti mericiho delice baterie (setri odber v spanku).
void hal_power_rail_on(void);
void hal_power_rail_off(void);

// Light sleep na `ms` milisekund (probuzeni casovacem, rychly navrat).
void hal_power_light_sleep_ms(uint32_t ms);

// Deep sleep - probuzeni stiskem tlacitka PWR (GPIO5). Nevraci se
// (po probuzeni se cip restartuje).
void hal_power_deep_sleep(void);

// true = tento start je probuzeni z deep sleepu tlacitkem PWR (ne zapnuti/reset).
bool hal_power_woke_by_button(void);

#ifdef __cplusplus
}
#endif

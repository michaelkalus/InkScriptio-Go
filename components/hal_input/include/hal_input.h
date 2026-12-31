// hal_input - uzivatelsky vstup: tlacitka + IMU
//
// Tlacitka (overeno z Waveshare BSP):
//   PWR  = GPIO5  -> HAL_BTN_A (hlavni akce / stop)
//   PLUS = GPIO4  -> HAL_BTN_B (side button: up/down, type, sleep)
//   BOOT = GPIO0  -> HAL_BTN_BOOT (the other side button, same functions as PLUS)
//   PWR is in the middle. Holding BOOT during power-on or reset starts the ROM
//   download mode, at run time it is an ordinary button.
// IMU: QMI8658 na sdilene I2C (0x6B) - vyzaduje inicializovanou hal_i2c.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HAL_BTN_A = 0,   // PWR
    HAL_BTN_B,       // PLUS
    HAL_BTN_BOOT,
} hal_btn_t;

typedef enum {
    HAL_BTN_EVT_CLICK = 0,
    HAL_BTN_EVT_DOUBLE,
    HAL_BTN_EVT_LONG,
} hal_btn_evt_t;

typedef void (*hal_input_btn_cb_t)(hal_btn_t btn, hal_btn_evt_t evt, void *ctx);

// Inicializace tlacitek. cb se vola z button task kontextu.
esp_err_t hal_input_buttons_init(hal_input_btn_cb_t cb, void *ctx);

// Called at every press and release of any button, about 10-15 ms after the contact.
// Runs in the button task: must be short. Set before hal_input_buttons_init.
void hal_input_set_edge_cb(void (*cb)(void));

// Data z IMU (surova + vypoctene naklony ve stupnich).
typedef struct {
    int16_t ax, ay, az;
    int16_t gx, gy, gz;
    float angle_x, angle_y, angle_z;
} hal_imu_data_t;

// Inicializace IMU (vyzaduje predem hal_i2c_init()).
esp_err_t hal_input_imu_init(void);

// Precteni IMU. Vraci false pokud data nejsou pripravena / chyba.
bool hal_input_imu_read(hal_imu_data_t *out);

#ifdef __cplusplus
}
#endif

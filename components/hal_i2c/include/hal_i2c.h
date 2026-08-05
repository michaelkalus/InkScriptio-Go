// hal_i2c - sdilena I2C master sbernice (port 0, SDA 42 / SCL 41)
//
// Sdileji ji: ES8311 + ES7210 (audio), QMI8658 (IMU), CST816 (touch).
// Piny overeny z Waveshare BSP. Inicializuj jednou pri bootu, ostatni
// komponenty si pres hal_i2c_bus() pridaji sve zarizeni.
#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

#define HAL_I2C_PIN_SDA  42
#define HAL_I2C_PIN_SCL  41
#define HAL_I2C_PORT     0

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace sbernice (idempotentni - druhe volani je no-op).
esp_err_t hal_i2c_init(void);

// Handle sbernice pro pridani zarizeni (NULL pokud neinicializovano).
i2c_master_bus_handle_t hal_i2c_bus(void);

#ifdef __cplusplus
}
#endif

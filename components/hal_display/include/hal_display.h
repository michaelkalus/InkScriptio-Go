// hal_display - HAL vrstva pro LCD (ST7789, 240x240, SPI2)
//
// Piny (overeno z Waveshare BSP): MOSI 39, SCLK 38, CS 21, DC 45, RST 40,
// BL 46, SPI2, 40 MHz, spi_mode 3.
//
// Zajistuje bring-up panelu (podsvit + SPI + ST7789) a vystavuje esp_lcd
// handles. Vlastni vykreslovani resi `ui` komponenta pres LVGL.
#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

#define HAL_DISPLAY_WIDTH  240
#define HAL_DISPLAY_HEIGHT 240

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace podsvitu (LEDC), SPI sbernice a ST7789 panelu.
esp_err_t hal_display_init(void);

// Podsvit 0-100 %.
void hal_display_backlight_set(uint8_t percent);

// esp_lcd handles pro LVGL port.
esp_lcd_panel_handle_t    hal_display_panel(void);
esp_lcd_panel_io_handle_t hal_display_io(void);

#ifdef __cplusplus
}
#endif

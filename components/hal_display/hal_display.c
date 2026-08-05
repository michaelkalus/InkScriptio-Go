#include "hal_display.h"

#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"

// --- Piny (overeno z Waveshare BSP) ---
#define PIN_SCLK   38
#define PIN_MOSI   39
#define PIN_CS     21
#define PIN_DC     45
#define PIN_RST    40
#define PIN_BL     46
#define LCD_HOST   SPI2_HOST
#define PIXCLK_HZ  (40 * 1000 * 1000)

#define BL_TIMER   LEDC_TIMER_0
#define BL_MODE    LEDC_LOW_SPEED_MODE
#define BL_CHANNEL LEDC_CHANNEL_0
#define BL_RES     LEDC_TIMER_13_BIT
#define BL_MAXDUTY 8191

static const char *TAG = "hal_display";
static esp_lcd_panel_handle_t s_panel = NULL;
static esp_lcd_panel_io_handle_t s_io = NULL;

static void backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode      = BL_MODE,
        .duty_resolution = BL_RES,
        .timer_num       = BL_TIMER,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t ch = {
        .gpio_num   = PIN_BL,
        .speed_mode = BL_MODE,
        .channel    = BL_CHANNEL,
        .timer_sel  = BL_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch));
}

void hal_display_backlight_set(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (BL_MAXDUTY * percent) / 100;
    ESP_ERROR_CHECK(ledc_set_duty(BL_MODE, BL_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(BL_MODE, BL_CHANNEL));
}

esp_err_t hal_display_init(void)
{
    backlight_init();

    spi_bus_config_t bus = {
        .sclk_io_num     = PIN_SCLK,
        .mosi_io_num     = PIN_MOSI,
        .miso_io_num     = -1,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = HAL_DISPLAY_WIDTH * 80 * (int)sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num       = PIN_CS,
        .dc_gpio_num       = PIN_DC,
        .spi_mode          = 3,           // shodne s Waveshare demo
        .pclk_hz           = PIXCLK_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits      = 8,
        .lcd_param_bits    = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order  = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(s_io, &panel_cfg, &s_panel));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));   // ST7789 na teto desce
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    ESP_LOGI(TAG, "display init OK");
    return ESP_OK;
}

esp_lcd_panel_handle_t hal_display_panel(void)
{
    return s_panel;
}

esp_lcd_panel_io_handle_t hal_display_io(void)
{
    return s_io;
}

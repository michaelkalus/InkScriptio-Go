#include "hal_power.h"

#include <math.h>
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_sleep.h"
#include "driver/rtc_io.h"
#include "esp_log.h"

// Tlacitko PWR pro probuzeni z deep sleep (aktivni v nule).
#define WAKE_BUTTON_GPIO  5

static const char *TAG = "hal_power";

// Delic na desce je 1:3 -> namerene napeti se nasobi 3.
#define BAT_DIVIDER_RATIO   3.0f

static adc_oneshot_unit_handle_t s_adc = NULL;
static adc_cali_handle_t s_cali = NULL;
static adc_channel_t s_channel;
static bool s_calibrated = false;

static bool cali_init(adc_unit_t unit, adc_channel_t ch, adc_atten_t atten)
{
    adc_cali_curve_fitting_config_t cfg = {
        .unit_id  = unit,
        .chan     = ch,
        .atten    = atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    esp_err_t err = adc_cali_create_scheme_curve_fitting(&cfg, &s_cali);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ADC cali unavailable (eFuse not burnt?): %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

bool hal_power_woke_by_button(void)
{
    return esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1;
}

esp_err_t hal_power_init(void)
{
    // charging status vstup (pull-up, aktivni v nule)
    gpio_config_t chg = {
        .intr_type    = GPIO_INTR_DISABLE,
        .mode         = GPIO_MODE_INPUT,
        .pin_bit_mask = 1ULL << HAL_POWER_PIN_CHARGING,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&chg);

    // enable pin mericiho delice (HIGH = mereni zapnuto)
    gpio_config_t en = {
        .intr_type    = GPIO_INTR_DISABLE,
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << HAL_POWER_PIN_BAT_EN,
    };
    gpio_config(&en);
    gpio_set_level(HAL_POWER_PIN_BAT_EN, 1);

    // ADC1, kanal = (GPIO - 1) pro GPIO1..10
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id  = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    s_channel = (adc_channel_t)(HAL_POWER_PIN_BAT_ADC - 1);
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_new_unit failed: %s", esp_err_to_name(err));
        return err;
    }
    adc_oneshot_chan_cfg_t ch_cfg = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten    = ADC_ATTEN_DB_12,
    };
    err = adc_oneshot_config_channel(s_adc, s_channel, &ch_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_config_channel failed: %s", esp_err_to_name(err));
        return err;
    }
    s_calibrated = cali_init(ADC_UNIT_1, s_channel, ADC_ATTEN_DB_12);
    ESP_LOGI(TAG, "power init OK (bat ADC GPIO%d, cali=%d)", HAL_POWER_PIN_BAT_ADC, s_calibrated);
    return ESP_OK;
}

float hal_power_battery_voltage(void)
{
    if (s_adc == NULL) {
        return 0.0f;
    }
    int raw = 0;
    if (adc_oneshot_read(s_adc, s_channel, &raw) != ESP_OK) {
        return 0.0f;
    }
    int mv = 0;
    if (s_calibrated && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) {
        return (mv / 1000.0f) * BAT_DIVIDER_RATIO;
    }
    // Fallback bez eFuse kalibrace: 12dB atten ~ 0..3100 mV pres 12-bit ADC.
    float mv_est = (raw * 3100.0f) / 4095.0f;
    return (mv_est / 1000.0f) * BAT_DIVIDER_RATIO;
}

int hal_power_battery_percent(void)
{
    float v = hal_power_battery_voltage();
    if (v <= 0.0f)   { return 0; }
    if (v < 3.52f)   { return 1; }
    if (v < 3.64f)   { return 20; }
    if (v < 3.76f)   { return 40; }
    if (v < 3.88f)   { return 60; }
    if (v < 4.0f)    { return 80; }
    return 100;
}

bool hal_power_is_charging(void)
{
    return gpio_get_level(HAL_POWER_PIN_CHARGING) == 0;
}

void hal_power_rail_on(void)
{
    gpio_set_level(HAL_POWER_PIN_BAT_EN, 1);
}

void hal_power_rail_off(void)
{
    gpio_set_level(HAL_POWER_PIN_BAT_EN, 0);
}

void hal_power_light_sleep_ms(uint32_t ms)
{
    esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
    esp_light_sleep_start();
}

void hal_power_deep_sleep(void)
{
    // RTC pull-up na wake pinu - digitalni pull-up (z button komponenty) se
    // v deep sleep vypne, takze bez tohoto by pin plaval a hrozilo falesne
    // probuzeni / neprobuzeni. (Pokud ma deska externi pull-up, je to no-op.)
    rtc_gpio_pullup_en(WAKE_BUTTON_GPIO);
    rtc_gpio_pulldown_dis(WAKE_BUTTON_GPIO);

    // Probuzeni stiskem PWR (GPIO5 -> log. 0).
    esp_sleep_enable_ext1_wakeup(1ULL << WAKE_BUTTON_GPIO, ESP_EXT1_WAKEUP_ANY_LOW);
    hal_power_rail_off();   // vypni mereni baterie kvuli odberu
    ESP_LOGI(TAG, "entering deep sleep (wake = PWR button)");
    esp_deep_sleep_start();
}

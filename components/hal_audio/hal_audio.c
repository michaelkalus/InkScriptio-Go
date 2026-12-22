#include "hal_audio.h"

#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_check.h"

#include "hal_i2c.h"

static const char *TAG = "hal_audio";

// --- Piny (overeno z Waveshare BSP) ---
#define PIN_MCLK   8
#define PIN_BCLK   9
#define PIN_LRCK   10
#define PIN_DOUT   12
#define PIN_DIN    11
#define PIN_PA     7

static i2s_chan_handle_t s_tx = NULL;   // vystup (ES8311)
static i2s_chan_handle_t s_rx = NULL;   // vstup (ES7210, TDM)
static esp_codec_dev_handle_t s_out = NULL;
static esp_codec_dev_handle_t s_in = NULL;

static const audio_codec_data_if_t *s_data_if = NULL;
static const audio_codec_ctrl_if_t *s_out_ctrl = NULL;
static const audio_codec_ctrl_if_t *s_in_ctrl = NULL;
static const audio_codec_if_t *s_out_codec = NULL;
static const audio_codec_if_t *s_in_codec = NULL;
static const audio_codec_gpio_if_t *s_gpio_if = NULL;

static volatile uint32_t s_overflows = 0;

static bool on_rx_overflow(i2s_chan_handle_t ch, i2s_event_data_t *ev, void *ctx)
{
    (void)ch;
    (void)ev;
    (void)ctx;
    s_overflows = s_overflows + 1;
    return false;
}

uint32_t hal_audio_overflows(void)
{
    return s_overflows;
}

static esp_err_t i2s_setup(void)
{
    i2s_chan_config_t chan_cfg = {
        .id                   = I2S_NUM_0,
        .role                 = I2S_ROLE_MASTER,
        .dma_desc_num         = 6,
        .dma_frame_num        = 240,
        .auto_clear_after_cb  = true,
        .auto_clear_before_cb = false,
        .intr_priority        = 0,
    };
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG, "i2s_new_channel");

    // Vystup: standardni I2S (ES8311)
    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = HAL_AUDIO_SAMPLE_RATE,
            .clk_src        = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple  = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = {
            .data_bit_width = I2S_DATA_BIT_WIDTH_16BIT,
            .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO,
            .slot_mode      = I2S_SLOT_MODE_STEREO,
            .slot_mask      = I2S_STD_SLOT_BOTH,
            .ws_width       = I2S_DATA_BIT_WIDTH_16BIT,
            .ws_pol         = false,
            .bit_shift      = true,
            .left_align     = true,
            .big_endian     = false,
            .bit_order_lsb  = false,
        },
        .gpio_cfg = {
            .mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_LRCK,
            .dout = PIN_DOUT, .din = I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };

    // Vstup: TDM (ES7210 = 4-slot ADC)
    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg = {
            .sample_rate_hz = HAL_AUDIO_SAMPLE_RATE,
            .clk_src        = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple  = I2S_MCLK_MULTIPLE_256,
            .bclk_div       = 8,
        },
        .slot_cfg = {
            .data_bit_width = I2S_DATA_BIT_WIDTH_16BIT,
            .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO,
            .slot_mode      = I2S_SLOT_MODE_STEREO,
            .slot_mask      = I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3,
            .ws_width       = I2S_TDM_AUTO_WS_WIDTH,
            .ws_pol         = false,
            .bit_shift      = true,
            .left_align     = false,
            .big_endian     = false,
            .bit_order_lsb  = false,
            .skip_mask      = false,
            .total_slot     = I2S_TDM_AUTO_SLOT_NUM,
        },
        .gpio_cfg = {
            .mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_LRCK,
            .dout = I2S_GPIO_UNUSED, .din = PIN_DIN,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "init tx std");
    ESP_RETURN_ON_ERROR(i2s_channel_init_tdm_mode(s_rx, &tdm_cfg), TAG, "init rx tdm");
    const i2s_event_callbacks_t cbs = { .on_recv_q_ovf = on_rx_overflow };
    ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(s_rx, &cbs, NULL), TAG, "rx callback");
    return ESP_OK;
}

esp_err_t hal_audio_init(void)
{
    i2c_master_bus_handle_t bus = hal_i2c_bus();
    if (bus == NULL) {
        ESP_LOGE(TAG, "I2C bus not initialized (call hal_i2c_init first)");
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(i2s_setup(), TAG, "i2s_setup");

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = I2S_NUM_0,
        .rx_handle = s_rx,
        .tx_handle = s_tx,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_cfg);
    s_gpio_if = audio_codec_new_gpio();
    if (s_data_if == NULL || s_gpio_if == NULL) {
        return ESP_FAIL;
    }

    // --- Vystup: ES8311 (DAC) ---
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr       = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = bus,
    };
    s_out_ctrl = audio_codec_new_i2c_ctrl(&i2c_cfg);

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if                   = s_out_ctrl,
        .gpio_if                   = s_gpio_if,
        .codec_mode                = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin                    = PIN_PA,
        .use_mclk                  = true,
        .hw_gain.pa_voltage        = 5.0f,
        .hw_gain.codec_dac_voltage = 3.3f,
    };
    s_out_codec = es8311_codec_new(&es8311_cfg);

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = s_out_codec,
        .data_if  = s_data_if,
    };
    s_out = esp_codec_dev_new(&dev_cfg);

    // --- Vstup: ES7210 (4 mikrofony) ---
    i2c_cfg.addr = ES7210_CODEC_DEFAULT_ADDR;
    s_in_ctrl = audio_codec_new_i2c_ctrl(&i2c_cfg);

    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if      = s_in_ctrl,
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4,
    };
    s_in_codec = es7210_codec_new(&es7210_cfg);

    dev_cfg.dev_type = ESP_CODEC_DEV_TYPE_IN;
    dev_cfg.codec_if = s_in_codec;
    s_in = esp_codec_dev_new(&dev_cfg);

    if (s_out == NULL || s_in == NULL) {
        ESP_LOGE(TAG, "esp_codec_dev_new failed");
        return ESP_FAIL;
    }

    // Vystup: mono 16 kHz
    esp_codec_dev_sample_info_t out_fs = {
        .bits_per_sample = HAL_AUDIO_BITS,
        .channel         = 1,
        .sample_rate     = HAL_AUDIO_SAMPLE_RATE,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_out, &out_fs), TAG, "open out");
    esp_codec_dev_set_out_vol(s_out, 60.0f);

    // Vstup: ES7210 4 sloty, ctou se data kanalu 0 -> mono
    esp_codec_dev_sample_info_t in_fs = {
        .bits_per_sample = HAL_AUDIO_BITS,
        .channel         = 4,
        .channel_mask    = ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0),
        .sample_rate     = HAL_AUDIO_SAMPLE_RATE,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_in, &in_fs), TAG, "open in");
    esp_codec_dev_set_in_channel_gain(s_in, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0),
                                      HAL_AUDIO_DEFAULT_MIC_GAIN_DB);

    ESP_LOGI(TAG, "audio init OK (mono %d Hz)", HAL_AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t hal_audio_read(void *buf, size_t bytes, size_t *out_read)
{
    if (s_in == NULL || buf == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    int err = esp_codec_dev_read(s_in, buf, bytes);
    if (err != ESP_CODEC_DEV_OK) {
        return ESP_FAIL;
    }
    if (out_read != NULL) {
        *out_read = bytes;
    }
    return ESP_OK;
}

esp_err_t hal_audio_write(const void *buf, size_t bytes)
{
    if (s_out == NULL || buf == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    // esp_codec_dev_write ocekava ne-const buffer
    return esp_codec_dev_write(s_out, (void *)buf, bytes) == ESP_CODEC_DEV_OK
               ? ESP_OK : ESP_FAIL;
}

void hal_audio_set_mic_gain_db(float db)
{
    if (s_in != NULL) {
        esp_codec_dev_set_in_channel_gain(s_in, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0), db);
    }
}

void hal_audio_set_speaker_volume(float vol)
{
    if (s_out != NULL) {
        esp_codec_dev_set_out_vol(s_out, vol);
    }
}

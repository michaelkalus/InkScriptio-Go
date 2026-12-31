#include "hal_input.h"

#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "iot_button.h"
#include "button_gpio.h"

#include "hal_i2c.h"
#include "driver/i2c_master.h"

static const char *TAG = "hal_input";

// ---------------- Tlacitka ----------------

#define BTN_A_GPIO     5   // PWR
#define BTN_B_GPIO     4   // PLUS
#define BTN_BOOT_GPIO  0

static hal_input_btn_cb_t s_btn_cb = NULL;
static void *s_btn_ctx = NULL;
static const hal_btn_t ID_A = HAL_BTN_A;
static const hal_btn_t ID_B = HAL_BTN_B;
static const hal_btn_t ID_BOOT = HAL_BTN_BOOT;

static void btn_trampoline(void *arg, void *usr)
{
    if (s_btn_cb == NULL || usr == NULL) {
        return;
    }
    button_event_t e = iot_button_get_event((button_handle_t)arg);
    hal_btn_evt_t ev;
    switch (e) {
    case BUTTON_SINGLE_CLICK:     ev = HAL_BTN_EVT_CLICK;  break;
    case BUTTON_DOUBLE_CLICK:     ev = HAL_BTN_EVT_DOUBLE; break;
    case BUTTON_LONG_PRESS_START: ev = HAL_BTN_EVT_LONG;   break;
    default: return;
    }
    s_btn_cb(*(const hal_btn_t *)usr, ev, s_btn_ctx);
}

static void (*s_edge_cb)(void) = NULL;

void hal_input_set_edge_cb(void (*cb)(void))
{
    s_edge_cb = cb;
}

static void edge_trampoline(void *arg, void *usr)
{
    (void)arg;
    (void)usr;
    if (s_edge_cb != NULL) {
        s_edge_cb();
    }
}

static esp_err_t make_button(int gpio, const hal_btn_t *id)
{
    button_config_t btn_cfg = {0};
    button_gpio_config_t gpio_cfg = {
        .gpio_num     = gpio,
        .active_level = 0,
    };
    button_handle_t h = NULL;
    esp_err_t err = iot_button_new_gpio_device(&btn_cfg, &gpio_cfg, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "button GPIO%d init failed: %s", gpio, esp_err_to_name(err));
        return err;
    }
    iot_button_register_cb(h, BUTTON_SINGLE_CLICK,     NULL, btn_trampoline, (void *)id);
    iot_button_register_cb(h, BUTTON_DOUBLE_CLICK,     NULL, btn_trampoline, (void *)id);
    iot_button_register_cb(h, BUTTON_LONG_PRESS_START, NULL, btn_trampoline, (void *)id);
    iot_button_register_cb(h, BUTTON_PRESS_DOWN,       NULL, edge_trampoline, NULL);
    iot_button_register_cb(h, BUTTON_PRESS_UP,         NULL, edge_trampoline, NULL);
    return ESP_OK;
}

esp_err_t hal_input_buttons_init(hal_input_btn_cb_t cb, void *ctx)
{
    s_btn_cb = cb;
    s_btn_ctx = ctx;
    esp_err_t err = make_button(BTN_A_GPIO, &ID_A);
    if (err != ESP_OK) {
        return err;
    }
    err = make_button(BTN_B_GPIO, &ID_B);
    if (err != ESP_OK) {
        return err;
    }
    err = make_button(BTN_BOOT_GPIO, &ID_BOOT);
    if (err != ESP_OK) {
        return err;
    }
    ESP_LOGI(TAG, "buttons init OK (A=GPIO%d, B=GPIO%d)", BTN_A_GPIO, BTN_B_GPIO);
    return ESP_OK;
}

// ---------------- IMU QMI8658 ----------------
// Registrove hodnoty jsou hardwarova konfigurace cipu (fakt, ne prevzaty kod).

#define QMI_ADDR        0x6B
#define QMI_WHO_AM_I    0
#define QMI_CTRL1       2
#define QMI_CTRL2       3
#define QMI_CTRL3       4
#define QMI_CTRL7       8
#define QMI_STATUS0     46
#define QMI_AX_L        53
#define QMI_RESET       96
#define QMI_WHO_AM_I_VAL 0x05

#define RAD_TO_DEG      57.29578f

static i2c_master_dev_handle_t s_imu = NULL;

static esp_err_t imu_read(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(s_imu, &reg, 1, data, len, pdMS_TO_TICKS(1000));
}

static esp_err_t imu_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_imu, buf, sizeof(buf), pdMS_TO_TICKS(1000));
}

esp_err_t hal_input_imu_init(void)
{
    i2c_master_bus_handle_t bus = hal_i2c_bus();
    if (bus == NULL) {
        ESP_LOGE(TAG, "I2C bus not initialized (call hal_i2c_init first)");
        return ESP_ERR_INVALID_STATE;
    }
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = QMI_ADDR,
        .scl_speed_hz    = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_imu);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IMU add_device failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t id = 0;
    if (imu_read(QMI_WHO_AM_I, &id, 1) != ESP_OK) {
        // Uvolni device a vynuluj handle - jinak by hal_input_imu_read() kazde
        // 2 s zbytecne zkousel I2C transakci s 1s timeoutem.
        ESP_LOGW(TAG, "IMU no ACK on I2C");
        i2c_master_bus_rm_device(s_imu);
        s_imu = NULL;
        return ESP_ERR_NOT_FOUND;
    }
    if (id != QMI_WHO_AM_I_VAL) {
        ESP_LOGW(TAG, "IMU WHO_AM_I=0x%02x (ocekavano 0x%02x)", id, QMI_WHO_AM_I_VAL);
    }

    imu_write(QMI_RESET, 0xb0);
    vTaskDelay(pdMS_TO_TICKS(100));
    imu_write(QMI_CTRL1, 0x40);   // serial IF, address auto-increment
    imu_write(QMI_CTRL7, 0x03);   // enable accel + gyro
    imu_write(QMI_CTRL2, 0x95);   // accel ODR / range
    imu_write(QMI_CTRL3, 0xd5);   // gyro ODR / range

    ESP_LOGI(TAG, "IMU init OK");
    return ESP_OK;
}

bool hal_input_imu_read(hal_imu_data_t *out)
{
    if (s_imu == NULL || out == NULL) {
        return false;
    }
    uint8_t status = 0;
    if (imu_read(QMI_STATUS0, &status, 1) != ESP_OK) {
        return false;
    }
    if (!(status & 0x03)) {
        return false;   // accel/gyro data not ready
    }
    uint8_t raw[12];
    if (imu_read(QMI_AX_L, raw, sizeof(raw)) != ESP_OK) {
        return false;
    }
    int16_t v[6];
    memcpy(v, raw, sizeof(raw));
    out->ax = v[0]; out->ay = v[1]; out->az = v[2];
    out->gx = v[3]; out->gy = v[4]; out->gz = v[5];

    float ax = out->ax, ay = out->ay, az = out->az;
    out->angle_x = atanf(ax / sqrtf(ay * ay + az * az)) * RAD_TO_DEG;
    out->angle_y = atanf(ay / sqrtf(ax * ax + az * az)) * RAD_TO_DEG;
    out->angle_z = atanf(sqrtf(ax * ax + ay * ay) / az) * RAD_TO_DEG;
    return true;
}

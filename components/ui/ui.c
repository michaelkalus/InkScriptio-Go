#include "ui.h"

#include <stdio.h>
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_check.h"

#include "hal_display.h"

static const char *TAG = "ui";

static lv_obj_t *s_title = NULL;
static lv_obj_t *s_rec = NULL;
static lv_obj_t *s_net = NULL;
static lv_obj_t *s_bat = NULL;

esp_err_t ui_init(void)
{
    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl_port_init");

    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle     = hal_display_io(),
        .panel_handle  = hal_display_panel(),
        .buffer_size   = HAL_DISPLAY_WIDTH * 80,
        .double_buffer = false,
        .hres          = HAL_DISPLAY_WIDTH,
        .vres          = HAL_DISPLAY_HEIGHT,
        .monochrome    = false,
        .rotation      = { .swap_xy = false, .mirror_x = false, .mirror_y = false },
        .flags = {
            .buff_dma = true,
            // Prohozeni bytu RGB565 (ST7789) resi u LVGL 8 config
            // CONFIG_LV_COLOR_16_SWAP (viz sdkconfig.defaults).
        },
    };
    lv_disp_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (disp == NULL) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return ESP_FAIL;
    }

    lvgl_port_lock(0);
    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x080A16), LV_PART_MAIN);

    s_title = lv_label_create(scr);
    lv_label_set_text(s_title, "AI-NOTER");
    lv_obj_set_style_text_color(s_title, lv_color_white(), 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 24);

    s_rec = lv_label_create(scr);
    lv_label_set_text(s_rec, "");
    lv_obj_set_style_text_color(s_rec, lv_color_hex(0xFF4040), 0);
    lv_obj_align(s_rec, LV_ALIGN_CENTER, 0, -6);

    s_net = lv_label_create(scr);
    lv_label_set_text(s_net, "WIFI ...");
    lv_obj_set_style_text_color(s_net, lv_color_hex(0x9EC8FF), 0);
    lv_obj_align(s_net, LV_ALIGN_BOTTOM_LEFT, 8, -34);

    s_bat = lv_label_create(scr);
    lv_label_set_text(s_bat, "BAT --");
    lv_obj_set_style_text_color(s_bat, lv_color_hex(0xC8C8D2), 0);
    lv_obj_align(s_bat, LV_ALIGN_BOTTOM_LEFT, 8, -12);
    lvgl_port_unlock();

    ESP_LOGI(TAG, "UI init OK");
    return ESP_OK;
}

void ui_set_status(bool wifi_connected, const char *ip, int battery_pct, bool charging)
{
    if (s_net == NULL || s_bat == NULL) {   // UI se neinicializovalo
        return;
    }
    if (!lvgl_port_lock(0)) {
        return;
    }
    char buf[48];
    if (wifi_connected && ip != NULL) {
        snprintf(buf, sizeof(buf), "NET %s", ip);
    } else {
        snprintf(buf, sizeof(buf), "WIFI ...");
    }
    lv_label_set_text(s_net, buf);

    snprintf(buf, sizeof(buf), "BAT %d%%%s", battery_pct, charging ? " CHG" : "");
    lv_label_set_text(s_bat, buf);
    lvgl_port_unlock();
}

void ui_show_recording(bool recording)
{
    if (s_rec == NULL) {   // UI se neinicializovalo
        return;
    }
    if (!lvgl_port_lock(0)) {
        return;
    }
    lv_label_set_text(s_rec, recording ? "REC" : "");
    lvgl_port_unlock();
}

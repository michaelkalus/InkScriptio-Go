#include "ui.h"

#include <stdio.h>
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_lcd_panel_ops.h"
#include "esp_check.h"

#include "hal_display.h"

static const char *TAG = "ui";

extern const lv_img_dsc_t ui_logo;   // ui_logo.c (generovano)

#define SPLASH_MS 2200

static lv_obj_t *s_main = NULL;      // status obrazovka
static lv_obj_t *s_splash = NULL;    // uvodni logo
static lv_obj_t *s_title = NULL;
static lv_obj_t *s_rec = NULL;       // REC (nahravani)
static lv_obj_t *s_trans = NULL;     // stav prepisu (UPLOAD/PREPIS/HOTOVO)
static lv_obj_t *s_queue = NULL;     // pocet cekajicich na prepis (fronta)
static lv_obj_t *s_mode = NULL;      // titulek rezimu (MEETING/UKOLY)
static lv_obj_t *s_net = NULL;
static lv_obj_t *s_bat = NULL;

// Po uplynuti splashe prepni na status obrazovku (bezi v LVGL tasku).
static void splash_done_cb(lv_timer_t *t)
{
    (void)t;
    // Jen kdyz je porad aktivni splash - browse mohl mezitim otevrit MENU
    // (invariant mode_tasks: navigace == displej; T5b kolo 4).
    if (s_main != NULL && lv_scr_act() == s_splash) {
        lv_scr_load(s_main);
    }
}

esp_err_t ui_init(bool left_handed)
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
        // Rotace 90 stupnu (tlacitka vlevo = levak) vs 270 stupnu (vpravo = pravak).
        .rotation = {
            .swap_xy  = true,
            .mirror_x = left_handed,
            .mirror_y = !left_handed,
        },
        .flags = {
            .buff_dma = true,
            // Prohozeni bytu RGB565 (ST7789) resi u LVGL 8 config
            // CONFIG_LV_COLOR_16_SWAP (viz sdkconfig.defaults).
        },
    };
    // Radic ST7789 ma pamet 240x320, panel z ni pokryva 240 radku. V orientaci
    // pro pravaka je zrcadlena osa s 320 radky, viditelna cast pak zacina az na
    // pozici 80 - bez posunu je obraz o 80 px vedle a zbytek displeje se neprekresli.
    esp_lcd_panel_set_gap(hal_display_panel(), left_handed ? 0 : 80, 0);

    lv_disp_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (disp == NULL) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return ESP_FAIL;
    }

    lvgl_port_lock(0);

    // --- Status obrazovka (zobrazi se po splashi) ---
    s_main = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_main, lv_color_hex(0x080A16), LV_PART_MAIN);

    s_title = lv_label_create(s_main);
    lv_label_set_text(s_title, "InkScriptio Go");
    lv_obj_set_style_text_color(s_title, lv_color_white(), 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 24);

    s_rec = lv_label_create(s_main);
    lv_label_set_text(s_rec, "");
    lv_obj_set_style_text_color(s_rec, lv_color_hex(0xFF4040), 0);
    lv_obj_align(s_rec, LV_ALIGN_CENTER, 0, -6);

    // Stav prepisu - samostatny radek pod titulkem (nezavisly na REC).
    s_trans = lv_label_create(s_main);
    lv_label_set_text(s_trans, "");
    lv_obj_set_style_text_color(s_trans, lv_color_hex(0xE6DC3C), 0);
    lv_obj_align(s_trans, LV_ALIGN_TOP_MID, 0, 50);

    // Fronta cekajicich na prepis (vpravo nahore).
    s_queue = lv_label_create(s_main);
    lv_label_set_text(s_queue, "");
    lv_obj_set_style_text_color(s_queue, lv_color_hex(0xE6DC3C), 0);
    lv_obj_align(s_queue, LV_ALIGN_TOP_RIGHT, -6, 4);

    // Titulek rezimu (MEETING/UKOLY) - protilehly rohu fronty, nastavuje se
    // pri bootu a po prepnuti (ui_set_mode_label).
    s_mode = lv_label_create(s_main);
    lv_label_set_text(s_mode, "");
    lv_obj_set_style_text_color(s_mode, lv_color_hex(0x9EC8FF), 0);
    lv_obj_align(s_mode, LV_ALIGN_TOP_LEFT, 6, 4);

    s_net = lv_label_create(s_main);
    lv_label_set_text(s_net, "WIFI ...");
    lv_obj_set_style_text_color(s_net, lv_color_hex(0x9EC8FF), 0);
    lv_obj_align(s_net, LV_ALIGN_BOTTOM_LEFT, 8, -34);

    s_bat = lv_label_create(s_main);
    lv_label_set_text(s_bat, "BAT --");
    lv_obj_set_style_text_color(s_bat, lv_color_hex(0xC8C8D2), 0);
    lv_obj_align(s_bat, LV_ALIGN_BOTTOM_LEFT, 8, -12);

    // --- Splash: InkScriptio logo na bilem pozadi ---
    s_splash = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_splash, lv_color_white(), LV_PART_MAIN);
    lv_obj_t *logo = lv_img_create(s_splash);
    lv_img_set_src(logo, &ui_logo);
    lv_obj_center(logo);

    lv_scr_load(s_splash);
    lv_timer_t *t = lv_timer_create(splash_done_cb, SPLASH_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
    lvgl_port_unlock();

    ESP_LOGI(TAG, "UI init OK (splash %d ms)", SPLASH_MS);
    return ESP_OK;
}

void ui_set_status(bool connected, bool portal, const char *ip,
                   const char *ap_ssid, const char *ap_pass,
                   int battery_pct, bool charging)
{
    if (s_net == NULL || s_bat == NULL) {   // UI se neinicializovalo
        return;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return;
    }
    char buf[128];
    if (portal) {
        // Setup rezim: vse potrebne k pripojeni na portal
        snprintf(buf, sizeof(buf), "WIFI SETUP\nAP: %s\nPW: %s\nIP: %s",
                 ap_ssid ? ap_ssid : "?",
                 ap_pass ? ap_pass : "?",
                 (ip != NULL && ip[0] != '\0') ? ip : "192.168.4.1");
        lv_label_set_text(s_net, buf);
        lv_label_set_text(s_bat, "");
    } else {
        if (connected && ip != NULL) {
            snprintf(buf, sizeof(buf), "NET %s", ip);
        } else {
            snprintf(buf, sizeof(buf), "WIFI ...");
        }
        lv_label_set_text(s_net, buf);
        snprintf(buf, sizeof(buf), "BAT %d%% %s", battery_pct, charging ? LV_SYMBOL_CHARGE : "");
        lv_label_set_text(s_bat, buf);
    }
    lvgl_port_unlock();
}

void ui_set_activity(const char *text)
{
    if (s_trans == NULL) {
        return;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return;
    }
    lv_label_set_text(s_trans, text != NULL ? text : "");
    lvgl_port_unlock();
}

void ui_set_pending(int n)
{
    if (s_queue == NULL) {
        return;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return;
    }
    if (n > 0) {
        char buf[16];
        snprintf(buf, sizeof(buf), LV_SYMBOL_UPLOAD " %d", n);
        lv_label_set_text(s_queue, buf);
    } else {
        lv_label_set_text(s_queue, "");
    }
    lvgl_port_unlock();
}

bool ui_set_mode_label(const char *txt)
{
    if (s_mode == NULL) {   // UI se neinicializovalo
        return false;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return false;
    }
    lv_label_set_text(s_mode, txt != NULL ? txt : "");
    lvgl_port_unlock();
    return true;
}

void ui_show_recording(bool recording, uint32_t seconds)
{
    if (s_rec == NULL) {   // UI se neinicializovalo
        return;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return;
    }
    if (recording) {
        char buf[40];
        unsigned mm = (unsigned)(seconds / 60) % 1000;   // strop pro predvidatelnou delku
        unsigned ss = (unsigned)(seconds % 60);
        snprintf(buf, sizeof(buf), LV_SYMBOL_AUDIO " REC %u:%02u", mm, ss);
        lv_label_set_text(s_rec, buf);
    } else {
        lv_label_set_text(s_rec, "");
    }
    lvgl_port_unlock();
}

bool ui_home_show(void)
{
    if (s_main == NULL) {
        return false;
    }
    if (!lvgl_port_lock(100)) {
        return false;
    }
    if (lv_scr_act() != s_main) {
        lv_scr_load(s_main);
    }
    lvgl_port_unlock();
    return true;
}

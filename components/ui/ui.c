#include "ui.h"

#include "i18n.h"

#include <stdio.h>
#include <string.h>
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_lcd_panel_ops.h"
#include "esp_check.h"

#include "hal_display.h"
#include "ui_theme.h"

static const char *TAG = "ui";

extern const lv_img_dsc_t ui_logo;   // ui_logo.c (generovano)

#define SPLASH_MS 2200
// Klik se ohlasi az kratce po pusteni tlacitka, proto start konci o chvili
// pozdeji nez logo - stisk behem loga se tak jeste pocita ke startu.
#define START_TAIL_MS 500

#define PRODUCT_NAME "InkScriptio Go"

static lv_obj_t *s_main = NULL;      // status obrazovka
static lv_obj_t *s_splash = NULL;    // uvodni logo
static volatile bool s_starting = false;   // viz ui_is_starting()
static lv_obj_t *s_title = NULL;
static lv_obj_t *s_rec = NULL;       // REC (nahravani)
static lv_obj_t *s_trans = NULL;     // transcription status (SENDING/TRANSCRIBING/DONE)
static lv_obj_t *s_queue = NULL;     // pocet cekajicich na prepis (fronta)
static lv_obj_t *s_mode = NULL;      // selected recording type
static lv_obj_t *s_net = NULL;
static lv_obj_t *s_bat = NULL;
static lv_obj_t *s_rec_dot = NULL;   // blikajici tecka u REC
static lv_obj_t *s_timer = NULL;     // velky cas nahravani
static lv_obj_t *s_meter = NULL;     // ukazatel mikrofonu (podklad + dalsi v nem)
static lv_obj_t *s_meter_fill[3];    // zelena / zluta / cervena cast
static lv_obj_t *s_meter_peak = NULL;
static bool s_recording = false;     // both guarded by the LVGL lock
static bool s_setup_text = false;    // s_net holds the setup information
static lv_obj_t *s_mic_text = NULL;  // GOOD SOUND / WEAK SOUND / NO SOUND? / TOO LOUD

// Svisle pozice (od horniho okraje) - viz design system, InkScriptio Go.
#define Y_TITLE     84
#define Y_REC       64
#define Y_TIMER     96
#define Y_ACTIVITY  144
#define SETUP_LINE_SPACE (-4)   // four lines stay below the status text
#define Y_METER     172
#define Y_METER_TXT 184
#define METER_W     (GO_SCR_W - 2 * GO_INSET)
#define METER_H     8
#define METER_MIN_DB   (-60)
#define METER_WARN_DB  (-20)   // zluta (jako OBS)
#define METER_RED_DB   (-9)    // cervena
#define REC_DOT_D   10
#define REC_DOT_GAP 6
#define QUEUE_W     48    // misto pro frontu vpravo dole
#define BAT_LOW_PCT 15

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

// One centered line. A long translation ends with dots, never outside the display.
static lv_obj_t *make_line(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int y)
{
    lv_obj_t *l = make_label(parent, font, color);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, GO_SCR_W - 2 * GO_INSET, lv_font_get_line_height(font));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static lv_obj_t *make_rect(lv_obj_t *parent, int w, int h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

static int meter_x(int db)
{
    if (db < METER_MIN_DB) {
        db = METER_MIN_DB;
    }
    if (db > 0) {
        db = 0;
    }
    return (db - METER_MIN_DB) * METER_W / -METER_MIN_DB;
}

static void mic_set_hidden(bool hidden)
{
    lv_obj_t *const all[] = { s_meter, s_mic_text };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        if (hidden) {
            lv_obj_add_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

#define MODE_BAT_W 80      // battery icon and percent next to the type name

static const char *battery_symbol(int pct)
{
    if (pct >= 90) return LV_SYMBOL_BATTERY_FULL;
    if (pct >= 65) return LV_SYMBOL_BATTERY_3;
    if (pct >= 40) return LV_SYMBOL_BATTERY_2;
    if (pct >= BAT_LOW_PCT) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

static void start_done_cb(lv_timer_t *t)
{
    (void)t;
    s_starting = false;
}

bool ui_is_starting(void)
{
    return s_starting;
}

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

    ui_theme_init();

    // --- Status obrazovka (zobrazi se po splashi) ---
    // Poradi dulezitosti (design system, InkScriptio Go): stav nahravani >
    // cas > fronta a sit > baterie. Pri nahravani ma obrazovku REC + cas.
    s_main = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_main, lv_color_hex(GO_BG), LV_PART_MAIN);
    lv_obj_clear_flag(s_main, LV_OBJ_FLAG_SCROLLABLE);

    // Horni radek: typ nahravky vlevo, baterie vpravo.
    s_mode = make_label(s_main, go_font_text, GO_TEXT_2);
    lv_label_set_long_mode(s_mode, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_mode, LV_HOR_RES - 2 * GO_INSET - MODE_BAT_W);
    lv_obj_set_height(s_mode, lv_font_get_line_height(go_font_text));   // else it wraps
    lv_obj_align(s_mode, LV_ALIGN_TOP_LEFT, GO_INSET, GO_INSET);

    s_bat = make_label(s_main, go_font_mono, GO_MUTED);
    lv_obj_align(s_bat, LV_ALIGN_TOP_RIGHT, -GO_INSET, GO_INSET);

    // Klid: nazev produktu.
    s_title = make_line(s_main, go_font_title, GO_TEXT_2, Y_TITLE);
    lv_label_set_text(s_title, PRODUCT_NAME);

    // Nahravani: tecka + REC, pod tim velky cas. Skryte, dokud se nenahrava.
    s_rec = make_label(s_main, go_font_title, GO_REC);
    lv_label_set_text(s_rec, "REC");
    lv_obj_align(s_rec, LV_ALIGN_TOP_MID, (REC_DOT_D + REC_DOT_GAP) / 2, Y_REC);
    lv_obj_add_flag(s_rec, LV_OBJ_FLAG_HIDDEN);

    s_rec_dot = lv_obj_create(s_main);
    lv_obj_remove_style_all(s_rec_dot);
    lv_obj_set_size(s_rec_dot, REC_DOT_D, REC_DOT_D);
    lv_obj_set_style_radius(s_rec_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_rec_dot, lv_color_hex(GO_REC), 0);
    lv_obj_set_style_bg_opa(s_rec_dot, LV_OPA_COVER, 0);
    lv_obj_update_layout(s_rec);
    lv_obj_align_to(s_rec_dot, s_rec, LV_ALIGN_OUT_LEFT_MID, -REC_DOT_GAP, 0);
    lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);

    s_timer = make_label(s_main, go_font_timer, GO_TEXT);
    lv_obj_align(s_timer, LV_ALIGN_TOP_MID, 0, Y_TIMER);
    lv_obj_add_flag(s_timer, LV_OBJ_FLAG_HIDDEN);

    // Transcription status (SENDING/TRANSCRIBING/DONE/...).
    s_trans = make_line(s_main, go_font_text, GO_WAIT, Y_ACTIVITY);

    // Ukazatel mikrofonu (jen pri nahravani): pruh a pod nim slovni hodnoceni.
    s_meter = make_rect(s_main, METER_W, METER_H, GO_LINE);
    lv_obj_align(s_meter, LV_ALIGN_TOP_LEFT, GO_INSET, Y_METER);
    static const uint32_t zone_color[3] = { GO_OK, GO_WAIT, GO_REC };
    static const int zone_from[3] = { METER_MIN_DB, METER_WARN_DB, METER_RED_DB };
    for (int i = 0; i < 3; i++) {
        s_meter_fill[i] = make_rect(s_meter, 0, METER_H, zone_color[i]);
        lv_obj_set_pos(s_meter_fill[i], meter_x(zone_from[i]), 0);
    }
    s_meter_peak = make_rect(s_meter, 2, METER_H, GO_TEXT);
    s_mic_text = make_line(s_main, go_font_text, GO_OK, Y_METER_TXT);
    mic_set_hidden(true);

    // Spodni radek: sit vlevo (v setup rezimu vic radku, roste nahoru),
    // fronta vpravo.
    s_net = make_label(s_main, go_font_mono, GO_MUTED);
    lv_label_set_text(s_net, LV_SYMBOL_WIFI " ...");
    lv_obj_set_width(s_net, GO_SCR_W - 2 * GO_INSET - QUEUE_W);
    lv_label_set_long_mode(s_net, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_net, LV_ALIGN_BOTTOM_LEFT, GO_INSET, -GO_INSET);

    s_queue = make_label(s_main, go_font_mono, GO_WAIT);
    lv_obj_align(s_queue, LV_ALIGN_BOTTOM_RIGHT, -GO_INSET, -GO_INSET);

    // --- Splash: InkScriptio logo na bilem pozadi ---
    s_splash = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_splash, lv_color_hex(GO_SPLASH_BG), LV_PART_MAIN);
    lv_obj_t *logo = lv_img_create(s_splash);
    lv_img_set_src(logo, &ui_logo);
    lv_obj_center(logo);

    lv_scr_load(s_splash);
    lv_timer_t *t = lv_timer_create(splash_done_cb, SPLASH_MS, NULL);
    lv_timer_set_repeat_count(t, 1);
    lv_timer_t *st = lv_timer_create(start_done_cb, SPLASH_MS + START_TAIL_MS, NULL);
    if (st != NULL) {
        lv_timer_set_repeat_count(st, 1);
        s_starting = true;
    }
    lvgl_port_unlock();

    ESP_LOGI(TAG, "UI init OK (splash %d ms)", SPLASH_MS);
    return ESP_OK;
}

// One line at the bottom: the address, or "..." without a connection. Call under the LVGL lock.
static void show_net_line(const char *ip)
{
    char buf[48];
    snprintf(buf, sizeof(buf), LV_SYMBOL_WIFI " %s", ip != NULL ? ip : "...");
    lv_obj_set_width(s_net, GO_SCR_W - 2 * GO_INSET - QUEUE_W);
    lv_obj_set_style_text_font(s_net, go_font_mono, 0);
    lv_obj_set_style_text_line_space(s_net, 0, 0);
    lv_label_set_text(s_net, buf);
    lv_obj_set_style_text_color(s_net, lv_color_hex(GO_MUTED), 0);
    s_setup_text = false;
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
    char buf[400];
    if (portal && !s_recording) {   // the microphone level needs the same place
        // Setup rezim: vse potrebne k pripojeni na portal
        snprintf(buf, sizeof(buf), LV_SYMBOL_WIFI " ");
        size_t n = strlen(buf);
        snprintf(buf + n, sizeof(buf) - n, _("SETUP\nNetwork: %s\nPassword: %s\nIP: %s"),
                 ap_ssid ? ap_ssid : "?",
                 ap_pass ? ap_pass : "?",
                 (ip != NULL && ip[0] != '\0') ? ip : "192.168.4.1");
        // Setup: plna sirka (fronta vpravo je prazdna), at se nazev site nezalomi
        // a 4 radky nezasahnou do stavove hlasky nad nimi.
        lv_obj_set_width(s_net, GO_SCR_W - 2 * GO_INSET);
        lv_obj_set_style_text_font(s_net, go_font_text, 0);   // the mono font is ASCII only
        lv_obj_set_style_text_line_space(s_net, SETUP_LINE_SPACE, 0);
        lv_label_set_text(s_net, buf);
        lv_obj_set_style_text_color(s_net, lv_color_hex(GO_TEXT_2), 0);   // jediny obsah obrazovky
        lv_label_set_text(s_bat, "");
        s_setup_text = true;
    } else {
        show_net_line(connected ? ip : NULL);
        snprintf(buf, sizeof(buf), "%s%d%% %s", charging ? LV_SYMBOL_CHARGE " " : "",
                 battery_pct, battery_symbol(battery_pct));
        lv_label_set_text(s_bat, buf);
        bool low = battery_pct < BAT_LOW_PCT && !charging;
        lv_obj_set_style_text_color(s_bat, lv_color_hex(low ? GO_WAIT : GO_MUTED), 0);
    }
    lvgl_port_unlock();
}

void ui_set_activity(const char *text, ui_act_tone_t tone)
{
    if (s_trans == NULL) {
        return;
    }
    if (!lvgl_port_lock(50)) {   // timeout - radeji preskoc update nez zaseknout task
        return;
    }
    lv_label_set_text(s_trans, text != NULL ? text : "");
    uint32_t color = tone == UI_ACT_OK ? GO_OK : tone == UI_ACT_ERROR ? GO_REC : GO_WAIT;
    lv_obj_set_style_text_color(s_trans, lv_color_hex(color), 0);
    lvgl_port_unlock();
}

bool ui_set_notice(const char *text)
{
    if (s_title == NULL) {
        return true;    // UI nebezi, neni co zkouset znovu
    }
    if (!lvgl_port_lock(500)) {
        return false;
    }
    lv_label_set_text(s_title, text != NULL ? text : PRODUCT_NAME);
    lv_obj_set_style_text_color(s_title, lv_color_hex(text != NULL ? GO_REC : GO_TEXT_2), 0);
    lvgl_port_unlock();
    return true;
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
    s_recording = recording;
    if (recording) {
        if (s_setup_text) {
            show_net_line(NULL);    // the next ui_set_status after the recording brings it back
        }
        char buf[16];
        unsigned mm = (unsigned)(seconds / 60) % 1000;   // strop pro predvidatelnou delku
        unsigned ss = (unsigned)(seconds % 60);
        snprintf(buf, sizeof(buf), "%u:%02u", mm, ss);
        lv_label_set_text(s_timer, buf);
        lv_obj_add_flag(s_title, LV_OBJ_FLAG_HIDDEN);   // cas nema konkurenci
        lv_obj_clear_flag(s_rec, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_timer, LV_OBJ_FLAG_HIDDEN);
        // Tecka blika 1 Hz (volani chodi po sekundach), jinak se nic neanimuje.
        if (seconds % 2 == 0) {
            lv_obj_clear_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(s_rec, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_timer, LV_OBJ_FLAG_HIDDEN);
        mic_set_hidden(true);
        lv_obj_clear_flag(s_title, LV_OBJ_FLAG_HIDDEN);
    }
    lvgl_port_unlock();
}

void ui_show_mic(int peak_db, int hold_db, const char *text, ui_mic_tone_t tone)
{
    if (s_meter == NULL) {
        return;
    }
    if (!lvgl_port_lock(20)) {   // jen ukazatel - radeji vynechat nez brzdit nahravani
        return;
    }
    int x = meter_x(peak_db);
    const int from[4] = { 0, meter_x(METER_WARN_DB), meter_x(METER_RED_DB), METER_W };
    for (int i = 0; i < 3; i++) {
        int w = (x < from[i + 1] ? x : from[i + 1]) - from[i];
        lv_obj_set_width(s_meter_fill[i], w > 0 ? w : 0);
    }
    int px = meter_x(hold_db) - 2;
    lv_obj_set_x(s_meter_peak, px > 0 ? px : 0);

    // Text jen pri zmene (kazde nastaveni znamena prekresleni).
    // Compared with the last text, a label with dots does not return the whole one.
    static const char *shown;
    const char *t = text != NULL ? text : "";
    if (shown != t) {
        shown = t;
        lv_label_set_text(s_mic_text, t);
        lv_obj_set_style_text_color(s_mic_text, lv_color_hex(tone == UI_MIC_ERROR ? GO_REC :
                                    tone == UI_MIC_WARN ? GO_WAIT : GO_OK), 0);
    }
    if (lv_obj_has_flag(s_meter, LV_OBJ_FLAG_HIDDEN)) {
        mic_set_hidden(false);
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

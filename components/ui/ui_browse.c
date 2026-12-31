// ui_browse - browse obrazovky (MENU / LIST / DETAIL) na vlastnim screenu s_scr
// (T5b). Vola je jen mode_tasks task. Objekty se vytvori jednou pri prvnim
// pouziti (LVGL heap 32 KB) a pak se jen prepisuji. Vzhled (barvy, fonty IBM Plex
// s Latin Extended-A, rozmery) je z ui_theme.h = design system InkScriptio Go.
#include "ui.h"
#include "i18n.h"

#include <stdio.h>
#include <string.h>
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "lvgl.h"
#include "ui_theme.h"

static const char *TAG = "ui_browse";

#define LOCK_MS  100
#define SCR_W    GO_SCR_W
#define SCR_H    GO_SCR_H
#define TITLE_H  GO_TITLE_H
#define ROW_H    GO_ROW_H
#define PAD      GO_ROW_PAD

_Static_assert(TITLE_H + UI_LIST_ROWS * ROW_H <= SCR_H, "seznam se nevejde na displej");

static lv_obj_t *s_scr;
static lv_obj_t *s_title_bar;
static lv_obj_t *s_title;
static lv_obj_t *s_count;          // "3/12" right of the title of a list
static lv_obj_t *s_list;
static lv_obj_t *s_row[UI_LIST_ROWS];
static lv_obj_t *s_row_edge[UI_LIST_ROWS];   // pruh vlevo = "tady jsi"
static lv_obj_t *s_row_icon[UI_LIST_ROWS];
static lv_obj_t *s_row_name[UI_LIST_ROWS];
static lv_obj_t *s_row_date[UI_LIST_ROWS];
static lv_obj_t *s_empty;
static lv_obj_t *s_det;
static lv_obj_t *s_det_text;
static lv_obj_t *s_det_end;
static lv_obj_t *s_qr_box;   // bily podklad QR kodu (klidova zona), vznika az pri prvnim pouziti
static lv_obj_t *s_qr;

// QR: platno 170 px vystredene na bilem ctverci 210 px (vejde se pod titulek,
// 212 px). Kod ma 25-33 modulu po 5-6 px -> kolem nej zbyva >= 4 moduly bile
// (klidova zona, kterou ctecky potrebuji).
#define QR_PX           170
#define QR_BOX          210
#define QR_HEAP_CREATE  8192   // platno 3748 B + objekty + docasne buffery, s rezervou
#define QR_HEAP_UPDATE  2048   // kodovani 2x <= 138 B + radek kresleni <= 510 B, s rezervou

static lv_obj_t *plain_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

// Vytvori browse screen jednou (volat pod drzenym LVGL lockem).
static void ensure_screen(void)
{
    if (s_scr != NULL) {
        return;
    }
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(GO_BG), 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    s_title_bar = plain_box(s_scr);
    lv_obj_set_pos(s_title_bar, 0, 0);
    lv_obj_set_size(s_title_bar, SCR_W, TITLE_H);
    lv_obj_set_style_bg_color(s_title_bar, lv_color_hex(GO_RAISED), 0);
    lv_obj_set_style_bg_opa(s_title_bar, LV_OPA_COVER, 0);

    s_title = text_label(s_title_bar, go_font_title, GO_TEXT);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_title, SCR_W - 2 * PAD);
    lv_obj_set_height(s_title, lv_font_get_line_height(go_font_title));   // else it wraps
    lv_obj_align(s_title, LV_ALIGN_LEFT_MID, PAD, 0);

    s_count = text_label(s_title_bar, go_font_title, GO_TEXT);
    lv_obj_align(s_count, LV_ALIGN_RIGHT_MID, -PAD, 0);

    s_list = plain_box(s_scr);
    lv_obj_set_pos(s_list, 0, TITLE_H);
    lv_obj_set_size(s_list, SCR_W, SCR_H - TITLE_H);
    for (int i = 0; i < UI_LIST_ROWS; i++) {
        s_row[i] = plain_box(s_list);
        lv_obj_set_pos(s_row[i], 0, i * ROW_H);
        lv_obj_set_size(s_row[i], SCR_W, ROW_H);
        lv_obj_set_style_bg_color(s_row[i], lv_color_hex(GO_SELECT), 0);
        lv_obj_set_style_bg_opa(s_row[i], LV_OPA_TRANSP, 0);
        s_row_edge[i] = plain_box(s_row[i]);
        lv_obj_set_pos(s_row_edge[i], 0, 0);
        lv_obj_set_size(s_row_edge[i], GO_SELECT_EDGE_W, ROW_H);
        lv_obj_set_style_bg_color(s_row_edge[i], lv_color_hex(GO_SELECT_EDGE), 0);
        lv_obj_set_style_bg_opa(s_row_edge[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(s_row_edge[i], LV_OBJ_FLAG_HIDDEN);
        s_row_icon[i] = text_label(s_row[i], go_font_text, GO_TEXT);
        lv_obj_align(s_row_icon[i], LV_ALIGN_LEFT_MID, PAD, 0);
        s_row_name[i] = text_label(s_row[i], go_font_text, GO_TEXT);
        lv_obj_align(s_row_name[i], LV_ALIGN_LEFT_MID, PAD + GO_ICON_W + GO_ICON_GAP, 0);
        s_row_date[i] = text_label(s_row[i], go_font_mono, GO_MUTED);
        lv_obj_align(s_row_date[i], LV_ALIGN_RIGHT_MID, -PAD, 0);
    }
    s_empty = text_label(s_list, go_font_text, GO_MUTED);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, 0, 0);

    s_det = lv_obj_create(s_scr);   // theme styl ponechan kvuli scrollbaru
    lv_obj_set_style_bg_opa(s_det, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_det, 0, 0);
    lv_obj_set_style_radius(s_det, 0, 0);
    lv_obj_set_style_pad_all(s_det, PAD, 0);
    lv_obj_set_pos(s_det, 0, TITLE_H);
    lv_obj_set_size(s_det, SCR_W, SCR_H - TITLE_H);
    lv_obj_set_flex_flow(s_det, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_det, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_det, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(s_det, lv_color_hex(GO_SELECT_EDGE), LV_PART_SCROLLBAR);
    s_det_text = text_label(s_det, go_font_text, GO_TEXT);
    lv_label_set_long_mode(s_det_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_det_text, lv_pct(100));
    s_det_end = text_label(s_det, go_font_text, GO_MUTED);
    lv_obj_add_flag(s_det_end, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_det, LV_OBJ_FLAG_HIDDEN);

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "browse screen created: lv mem used %d%% frag %d%% free %u B",
             mon.used_pct, mon.frag_pct, (unsigned)mon.free_size);
}

static void show_screen(void)
{
    if (lv_scr_act() != s_scr) {
        lv_scr_load(s_scr);
    }
}

static void hide_qr(void)
{
    if (s_qr_box != NULL) {
        lv_obj_add_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
    }
}

static void show_list_part(void)
{
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_det, LV_OBJ_FLAG_HIDDEN);
    hide_qr();
}

static void show_detail_part(void)
{
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_det, LV_OBJ_FLAG_HIDDEN);
    hide_qr();
}

static const char *state_sym(ui_item_state_t s)
{
    switch (s) {
    case UI_ITEM_DONE:  return LV_SYMBOL_OK;
    case UI_ITEM_ERROR: return LV_SYMBOL_CLOSE;
    case UI_ITEM_ON_WEB: return LV_SYMBOL_UPLOAD;
    case UI_ITEM_NO_TXT: return "-";
    default:            return LV_SYMBOL_REFRESH;
    }
}

static uint32_t state_col(ui_item_state_t s)
{
    switch (s) {
    case UI_ITEM_DONE:  return GO_OK;
    case UI_ITEM_ERROR: return GO_REC;
    case UI_ITEM_ON_WEB: return GO_OK;
    case UI_ITEM_NO_TXT: return GO_MUTED;
    default:            return GO_WAIT;
    }
}

static void set_row(int i, const char *icon, uint32_t icon_col, const char *name,
                    const char *date, bool selected)
{
    lv_obj_clear_flag(s_row[i], LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_row_icon[i], icon);
    lv_obj_set_style_text_color(s_row_icon[i], lv_color_hex(icon_col), 0);
    lv_label_set_text(s_row_name[i], name);
    lv_label_set_text(s_row_date[i], date);
    lv_obj_set_style_bg_opa(s_row[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (selected) {
        lv_obj_clear_flag(s_row_edge[i], LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_row_edge[i], LV_OBJ_FLAG_HIDDEN);
    }
    // Na vybranem radku (GO_SELECT) ma GO_MUTED malo kontrastu -> GO_TEXT_2.
    lv_obj_set_style_text_color(s_row_date[i], lv_color_hex(selected ? GO_TEXT_2 : GO_MUTED), 0);
}

// The count is always whole, the title gives way and ends with dots.
static void set_title(const char *title, const char *count)
{
    lv_label_set_text(s_count, count);
    lv_point_t sz;
    lv_txt_get_size(&sz, count, go_font_title, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_width(s_title, SCR_W - 2 * PAD - (sz.x > 0 ? sz.x + PAD : 0));
    lv_label_set_text(s_title, title);
}

bool ui_show_menu(const char *const *items, int count, int selected)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    set_title(_("MENU"), "");
    show_list_part();
    lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < UI_LIST_ROWS; i++) {
        if (items == NULL || i >= count) {
            lv_obj_add_flag(s_row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        set_row(i, i == selected ? LV_SYMBOL_RIGHT : "", GO_TEXT, items[i], "", i == selected);
    }
    show_screen();
    lvgl_port_unlock();
    return true;
}

bool ui_show_browse_list(const ui_row_t *rows, int count, int selected_in_window,
                         int total, int first_index, const char *title)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    char cnt[24] = "";
    if (total > 0) {
        snprintf(cnt, sizeof(cnt), "%d/%d", first_index + selected_in_window + 1, total);
    }
    set_title(title, cnt);
    show_list_part();
    if (rows == NULL || count <= 0) {
        for (int i = 0; i < UI_LIST_ROWS; i++) {
            lv_obj_add_flag(s_row[i], LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(s_empty, _("No recordings"));   // i18n: max=22
        lv_obj_clear_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < UI_LIST_ROWS; i++) {
            if (i >= count) {
                lv_obj_add_flag(s_row[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            set_row(i, state_sym(rows[i].state), state_col(rows[i].state), rows[i].name,
                    rows[i].date, i == selected_in_window);
        }
    }
    show_screen();
    lvgl_port_unlock();
    return true;
}

static void set_detail_title(const char *title, ui_item_state_t state, bool busy)
{
    char t[96];
    snprintf(t, sizeof(t), "%s %s%s%s", title != NULL ? title : "", state_sym(state),
             busy ? "  " : "", busy ? _("[WORKING]") : "");   // i18n: max=12
    set_title(t, "");
}

// Novy obsah detailu od vrchu (pod lockem): text, skryty [konec], scroll 0, layout.
static void set_detail_text(const char *text, uint32_t color)
{
    show_detail_part();
    lv_label_set_text(s_det_text, text != NULL ? text : "");
    lv_obj_set_style_text_color(s_det_text, lv_color_hex(color), 0);
    lv_obj_add_flag(s_det_end, LV_OBJ_FLAG_HIDDEN);
    lv_obj_scroll_to_y(s_det, 0, LV_ANIM_OFF);
    lv_obj_update_layout(s_det);
}

bool ui_browse_detail_show_page(const char *title, ui_item_state_t state, bool worker_busy,
                                const char *page, bool at_bottom)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    set_detail_title(title, state, worker_busy);
    set_detail_text(page, GO_TEXT);
    if (at_bottom) {
        lv_coord_t bottom = lv_obj_get_scroll_bottom(s_det);
        if (bottom > 0) {
            lv_obj_scroll_by(s_det, 0, -bottom, LV_ANIM_OFF);
        }
    }
    show_screen();
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "browse page set: lv mem used %d%% frag %d%% free %u B",
             mon.used_pct, mon.frag_pct, (unsigned)mon.free_size);
    lvgl_port_unlock();
    return true;
}

bool ui_browse_detail_show_msg(const char *title, ui_item_state_t state, const char *msg)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    set_detail_title(title, state, false);
    set_detail_text(msg, GO_MUTED);
    show_screen();
    lvgl_port_unlock();
    return true;
}

bool ui_show_info(const char *title, const char *text)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    set_title(title != NULL ? title : "", "");
    set_detail_text(text, GO_TEXT);
    show_screen();
    lvgl_port_unlock();
    return true;
}

ui_qr_res_t ui_show_qr(const char *title, const char *data)
{
#if LV_USE_QRCODE
    if (data == NULL || data[0] == '\0') {
        return UI_QR_UNAVAILABLE;
    }
    if (!lvgl_port_lock(LOCK_MS)) {
        return UI_QR_LOCK_FAIL;
    }
    ensure_screen();
    // LVGL pri nedostatku pameti nevraci chybu, ale zastavi se v assertu (se
    // zamkem v ruce). Proto se souvisly volny blok overuje predem: platno kodu
    // (~3,8 kB, vznika jednou) a docasne buffery kodovani + kresleni.
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    if (mon.free_biggest_size < (s_qr == NULL ? QR_HEAP_CREATE : QR_HEAP_UPDATE)) {
        ESP_LOGW(TAG, "QR: malo pameti LVGL (nejvetsi blok %u B)", (unsigned)mon.free_biggest_size);
        lvgl_port_unlock();
        return UI_QR_UNAVAILABLE;
    }
    if (s_qr_box == NULL) {
        s_qr_box = plain_box(s_scr);
        lv_obj_set_size(s_qr_box, QR_BOX, QR_BOX);
        lv_obj_align(s_qr_box, LV_ALIGN_TOP_MID, 0, TITLE_H + (SCR_H - TITLE_H - QR_BOX) / 2);
        lv_obj_set_style_bg_color(s_qr_box, lv_color_hex(GO_SPLASH_BG), 0);   // papir
        lv_obj_set_style_bg_opa(s_qr_box, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
        s_qr = lv_qrcode_create(s_qr_box, QR_PX, lv_color_black(), lv_color_white());
        lv_obj_center(s_qr);
    }
    // update platno nejdriv smaze -> pri neuspechu se bily ctverec schova
    bool ok = lv_qrcode_update(s_qr, data, strlen(data)) == LV_RES_OK;
    if (ok) {
        set_title(title != NULL ? title : "", "");
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_det, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
        show_screen();
    } else {
        lv_obj_add_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
    }
    lvgl_port_unlock();
    return ok ? UI_QR_OK : UI_QR_UNAVAILABLE;
#else
    (void)title;
    (void)data;
    return UI_QR_UNAVAILABLE;   // sestaveni bez CONFIG_LV_USE_QRCODE: jen text
#endif
}

bool ui_browse_detail_show_end(void)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return false;
    }
    ensure_screen();
    lv_label_set_text(s_det_end, _("[end]"));
    lv_obj_clear_flag(s_det_end, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(s_det);
    lv_coord_t bottom = lv_obj_get_scroll_bottom(s_det);
    if (bottom > 0) {
        lv_obj_scroll_by(s_det, 0, -bottom, LV_ANIM_OFF);   // zaporne dy = pohled dolu
    }
    lvgl_port_unlock();
    return true;
}

// Moves the view by one screen less a line, so that one line stays visible.
static ui_scroll_res_t detail_scroll(bool down)
{
    if (!lvgl_port_lock(LOCK_MS)) {
        return UI_SCROLL_LOCK_FAIL;
    }
    ui_scroll_res_t r = UI_SCROLL_AT_EDGE;
    if (s_det != NULL) {
        lv_obj_update_layout(s_det);
        lv_coord_t left = down ? lv_obj_get_scroll_bottom(s_det) : lv_obj_get_scroll_top(s_det);
        if (left > 0) {
            lv_coord_t step = lv_obj_get_content_height(s_det) - lv_font_get_line_height(go_font_text);
            if (step < 1) {
                step = 1;
            }
            if (step > left) {
                step = left;
            }
            lv_obj_scroll_by(s_det, 0, down ? -step : step, LV_ANIM_OFF);
            r = UI_SCROLL_MOVED;
        }
    }
    lvgl_port_unlock();
    return r;
}

ui_scroll_res_t ui_browse_detail_scroll_down(void)
{
    return detail_scroll(true);
}

ui_scroll_res_t ui_browse_detail_scroll_up(void)
{
    return detail_scroll(false);
}

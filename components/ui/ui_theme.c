// ui_theme - fonty InkScriptio Go s fallbackem (viz ui_theme.h).
#include "ui_theme.h"

LV_FONT_DECLARE(go_font_text_14);
LV_FONT_DECLARE(go_font_title_18);
LV_FONT_DECLARE(go_font_mono_14);
LV_FONT_DECLARE(go_font_timer_40);

// Generovane fonty jsou const; fallback se nastavuje na mutable kopii.
static lv_font_t s_text;
static lv_font_t s_title;
static lv_font_t s_mono;
static lv_font_t s_timer;

const lv_font_t *go_font_text  = &go_font_text_14;
const lv_font_t *go_font_title = &go_font_title_18;
const lv_font_t *go_font_mono  = &go_font_mono_14;
const lv_font_t *go_font_timer = &go_font_timer_40;

void ui_theme_init(void)
{
    s_text = go_font_text_14;
    s_text.fallback = &lv_font_montserrat_14;    // LV_SYMBOL_* glyfy

    s_title = go_font_title_18;
    s_title.fallback = &lv_font_montserrat_14;   // symbol stavu v titulku detailu

    // Mono ma jen ASCII: diakritika (SSID) z textoveho fontu, symboly dal z Montserratu.
    s_mono = go_font_mono_14;
    s_mono.fallback = &s_text;

    s_timer = go_font_timer_40;
    s_timer.fallback = &lv_font_montserrat_14;

    go_font_text  = &s_text;
    go_font_title = &s_title;
    go_font_mono  = &s_mono;
    go_font_timer = &s_timer;
}

// ui_theme - vzhled InkScriptio Go (paleta, fonty, rozmery).
//
// Zdroj pravdy: design system InkScriptio, .interface-design/system.md, sekce
// "InkScriptio Go" -> Device screen. Jmena GO_* odpovidaji tabulce tam; hex
// hodnoty jsou z ink skaly webove aplikace a z tmaveho pasu webu. Barvy a fonty
// se v ui*.c pouzivaji jen pres tento header (zadne hex literaly jinde).
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- Paleta (lv_color_hex; panel RGB565 se swapem bytu) ----
#define GO_BG           0x071F2F   // ink-900, pozadi obrazovky
#define GO_RAISED       0x0A2A3E   // ink-800, titulkovy pruh
#define GO_SELECT       0x093C5B   // ink-600, vybrany radek (vypln)
#define GO_SELECT_EDGE  0x5585A7   // ink-400, 3 px pruh vlevo u vybraneho radku
#define GO_LINE         0x21455D   // web --dark-line, oddelovace
#define GO_TEXT         0xE3EBF0   // web --on-dark, hlavni text
#define GO_TEXT_2       0xB7CDDD   // ink-200, vedlejsi text
#define GO_MUTED        0x88ABC4   // ink-300, meta (datum, baterie, napoveda)
#define GO_REC          0xF87171   // red-400, nahravani, chyby
#define GO_OK           0x4ADE80   // green-400, hotovo
#define GO_WAIT         0xFBBF24   // amber-400, ceka / fronta / slaba baterie
#define GO_SPLASH_BG    0xFFFFFF   // splash s logem (papir)

// ---- Rozmery (zakladni jednotka 4 px) ----
#define GO_SCR_W        240
#define GO_SCR_H        240
#define GO_INSET        8          // bezpecny okraj (zakulacene rohy rameckem)
#define GO_TITLE_H      28
#define GO_ROW_H        32
#define GO_ROW_PAD      8
#define GO_SELECT_EDGE_W 3
#define GO_ICON_W       16
#define GO_ICON_GAP     6

// ---- Fonty (IBM Plex, generuje fonts/gen_fonts.sh) ----
// Pouzivat tyto ukazatele: maji nastaveny fallback na lv_font_montserrat_14
// (glyfy LV_SYMBOL_*). Platne az po ui_init().
extern const lv_font_t *go_font_text;    // IBM Plex Sans Medium 14 (seznamy, text prepisu)
extern const lv_font_t *go_font_title;   // IBM Plex Sans SemiBold 18 (titulky)
extern const lv_font_t *go_font_mono;    // IBM Plex Mono Medium 14 (cisla, IP, baterie)
extern const lv_font_t *go_font_timer;   // IBM Plex Mono SemiBold 40, jen "0-9:" (REC cas)

// Nastavi fallbacky fontu (volat jednou pod LVGL lockem, pred vytvorenim objektu).
void ui_theme_init(void);

#ifdef __cplusplus
}
#endif

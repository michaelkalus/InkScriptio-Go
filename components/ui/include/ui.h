// ui - LVGL UI vrstva (staveji na esp_lvgl_port nad hal_display panelem)
//
// Phase 0: jednoduchy status screen (titulek, WiFi/IP, baterie, indikace
// nahravani). Obrazovky pro meeting/notes rezim pribudou v Phase 1/3.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Inicializace LVGL portu + status obrazovky (po hal_display_init()).
// left_handed = true -> tlacitka vlevo (levak), false -> vpravo (pravak).
esp_err_t ui_init(bool left_handed);

// true = po startu jeste sviti (nebo prave zhaslo) logo a neni co ovladat.
bool ui_is_starting(void);

// Aktualizace status radku (thread-safe, bere si LVGL lock).
// portal=true -> setup rezim: zobrazi SSID/heslo/IP portalu (ap_ssid/ap_pass).
void ui_set_status(bool connected, bool portal, const char *ip,
                   const char *ap_ssid, const char *ap_pass,
                   int battery_pct, bool charging);

// Indikace nahravani (zobrazi "REC m:ss"; recording=false skryje).
void ui_show_recording(bool recording, uint32_t seconds);

// Status text in the middle, already translated. The tone sets the color. "" hides it.
typedef enum { UI_ACT_WAIT = 0, UI_ACT_OK, UI_ACT_ERROR } ui_act_tone_t;
void ui_set_activity(const char *text, ui_act_tone_t tone);

// Ukazatel mikrofonu pod casem nahravani (dBFS, -60..0): vypln = aktualni
// spicka, znacka = posledni maximum. text = slovni hodnoceni pod pruhem (NULL = nic).
// Zmizi s ui_show_recording(false). Pri zhasnutem displeji nevolat.
typedef enum { UI_MIC_OK = 0, UI_MIC_WARN, UI_MIC_ERROR } ui_mic_tone_t;
void ui_show_mic(int peak_db, int hold_db, const char *text, ui_mic_tone_t tone);

// Vyrazne upozorneni na domovske obrazovce misto nazvu produktu (na rozdil od
// ui_set_activity ho neprepise stav prepisu). NULL = zpet nazev produktu.
// false = displej byl zaneprazdneny, zkusit znovu.
bool ui_set_notice(const char *text);

// Pocet nahravek cekajicich na prepis (fronta). 0 skryje.
void ui_set_pending(int n);

// Selected recording type on the home screen; a long name ends with dots.
// Vraci true = zapsano, false = timeout locku / UI neinicializovano.
bool ui_set_mode_label(const char *txt);

// ---- Browse UI (T5b) - vola JEN mode_tasks task, nikdy button callback ----
// Neutralni typy: ui NEzavisi na svc_jobs (svc_jobs REQUIRES ui -> cyklus).
// Vsechny funkce berou LVGL lock s timeoutem; false = lock timeout, obrazovka
// se nezmenila (volajici necommituje navigaci). Vstupy se synchronne kopiruji,
// zadny pointer se nedrzi.

// ON_WEB = server nahravku uz ma (409 duplicate), prepis je jen na webu.
// NO_TXT = bez prepisu, sama se neodesle (napr. zamerne smazany prepis).
typedef enum { UI_ITEM_PENDING = 0, UI_ITEM_ERROR = 1, UI_ITEM_DONE = 2, UI_ITEM_ON_WEB = 3,
               UI_ITEM_NO_TXT = 4 } ui_item_state_t;

typedef struct {
    char            name[24];   // "rec_0051" (bez .wav), vlastni kopie
    ui_item_state_t state;
    char            date[8];    // "08-10" / "--"
} ui_row_t;

#define UI_LIST_ROWS 6   // viditelne radky seznamu (pool objektu, LVGL heap 32 KB)

typedef enum { UI_SCROLL_MOVED = 0, UI_SCROLL_AT_EDGE, UI_SCROLL_LOCK_FAIL } ui_scroll_res_t;

bool ui_home_show(void);
bool ui_show_menu(const char *const *items, int count, int selected);
// Okno seznamu: rows[0..count) (count <= UI_LIST_ROWS), kurzor selected_in_window,
// total = pocet nactenych polozek, first_index = index prvniho radku okna.
// count == 0 -> hlaska "No recordings". title = type of the recordings.
bool ui_show_browse_list(const ui_row_t *rows, int count, int selected_in_window,
                         int total, int first_index, const char *title);
// Detail: new page (NUL-terminated), from the top or (at_bottom) scrolled to its end;
// [WORKING] when worker_busy.
bool ui_browse_detail_show_page(const char *title, ui_item_state_t state, bool worker_busy,
                                const char *page, bool at_bottom);
// Detail bez textu prepisu (PENDING/ERROR/chyba cteni/prazdny).
bool ui_browse_detail_show_msg(const char *title, ui_item_state_t state, const char *msg);
// "[end]" pod textem + scroll na konec.
bool ui_browse_detail_show_end(void);
// Informacni obrazovka (napr. Portal): titulek bez stavove ikony, text v plne
// barve od vrchu. Vraci false pri timeoutu zamku (nic se nezmenilo).
bool ui_show_info(const char *title, const char *text);
// QR kod pres celou plochu pod titulkem (tmave moduly na bilem podkladu).
// UNAVAILABLE = kod nejde zobrazit (malo pameti LVGL, data se nevejdou, QR neni
// v sestaveni) - displej zustal beze zmeny a volajici ma ukazat text.
typedef enum { UI_QR_OK = 0, UI_QR_LOCK_FAIL, UI_QR_UNAVAILABLE } ui_qr_res_t;
ui_qr_res_t ui_show_qr(const char *title, const char *data);
// Detail: scroll by a screen; AT_EDGE = the end (start) of the current page.
ui_scroll_res_t ui_browse_detail_scroll_down(void);
ui_scroll_res_t ui_browse_detail_scroll_up(void);

#ifdef __cplusplus
}
#endif

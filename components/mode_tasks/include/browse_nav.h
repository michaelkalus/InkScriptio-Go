// browse_nav - cisty navigacni automat browse UI (T5b). Bez ESP-IDF.
// Vstup (gesto / prikaz) + commitnuty stav -> kandidatni stav + akce, kterou
// mode_tasks vykona a teprve po uspesnem renderu kandidata commitne.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { NAV_HOME = 0, NAV_MENU, NAV_LIST, NAV_DETAIL, NAV_INFO } nav_screen_t;

typedef enum {
    NAV_IN_A_CLICK = 0,
    NAV_IN_UP,         // the top side button
    NAV_IN_DOWN,       // the bottom side button
    NAV_IN_A_DOUBLE,   // zpet na HOME z browse
    NAV_IN_GO_HOME,    // prikaz (A-long start nahravky)
    NAV_IN_SET_MODE,   // prikaz (B-double, rezim uz commitnuty v NVS)
} nav_input_t;

typedef enum {
    NAV_ACT_NONE = 0,     // nic (navigace beze zmeny)
    NAV_ACT_LABEL_ONLY,   // jen titulek rezimu na HOME, navigace beze zmeny
    NAV_ACT_SHOW_HOME,
    NAV_ACT_SHOW_MENU,
    NAV_ACT_LOAD_LIST,    // nacist seznam znovu + vykreslit
    NAV_ACT_SHOW_LIST,    // prekreslit seznam z nactenych polozek (posun kurzoru)
    NAV_ACT_OPEN_DETAIL,  // otevrit detail polozky list_sel
    NAV_ACT_DETAIL_DOWN,  // scroll / dalsi stranka / [konec]
    NAV_ACT_DETAIL_UP,    // scroll back / previous page, stops at the start
    NAV_ACT_SHOW_INFO,    // informacni obrazovka polozky menu_sel (Portal, Info)
} nav_action_t;

typedef struct {
    nav_screen_t screen;
    int menu_sel;
    int list_sel;
    int list_first;
    int list_total;
    int info_page;   // NAV_INFO: 0 = text, 1.. = QR kody (kolik jich je, vi az vykonavatel)
} nav_state_t;

// Nejvyssi pocet stranek INFO (text + 2 QR kody v rezimu nastaveni). Kdyz ma
// obrazovka min stranek, vykonavatel pri renderu vrati kandidata na stranku 0.
#define NAV_INFO_PAGES 3
#define NAV_INFO_LAST  (-1)   // "the last page", resolved by browse_info_page()

#define NAV_MENU_ITEMS      4
#define NAV_MENU_RECORDINGS 0   // "Nahravky"
#define NAV_MENU_PORTAL     1   // "Portal" (adresa a heslo portalu)
#define NAV_MENU_INFO       2   // "Info" (verze firmwaru)
#define NAV_MENU_BACK       3   // "Zpet"

// Direction of a side button (+/KEY or BOOT) by its position. PWR is in the middle;
// left-handed has +/KEY on top, right-handed is turned over by 180 degrees.
nav_input_t browse_side_input(bool is_plus, bool left_handed);

// The INFO page that is really shown when there are qr_n QR codes: NAV_INFO_LAST ->
// the last one, a page that does not exist -> 0 (text).
int browse_info_page(int page, int qr_n);

nav_action_t browse_nav_step(const nav_state_t *cur, nav_input_t in, int list_rows,
                             nav_state_t *cand);

#ifdef __cplusplus
}
#endif

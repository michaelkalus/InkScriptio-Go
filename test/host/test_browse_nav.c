// Host test navigacniho automatu browse UI (browse_nav).
#include <stdio.h>
#include "browse_nav.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static nav_state_t st(nav_screen_t s, int msel, int lsel, int lfirst, int ltotal)
{
    nav_state_t n = { s, msel, lsel, lfirst, ltotal, 0 };
    return n;
}

static void test_home(void)
{
    nav_state_t c, h = st(NAV_HOME, 0, 0, 0, 0);
    CHECK(browse_nav_step(&h, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_MENU && c.screen == NAV_MENU && c.menu_sel == 0);
    CHECK(browse_nav_step(&h, NAV_IN_DOWN, 6, &c) == NAV_ACT_NONE && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&h, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_NONE);
    CHECK(browse_nav_step(&h, NAV_IN_GO_HOME, 6, &c) == NAV_ACT_NONE);
    CHECK(browse_nav_step(&h, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LABEL_ONLY && c.screen == NAV_HOME);
}

static void test_menu(void)
{
    // 4 polozky: Nahravky, Portal, Info, Zpet
    nav_state_t c, m = st(NAV_MENU, NAV_MENU_RECORDINGS, 0, 0, 0);
    nav_state_t m1 = st(NAV_MENU, NAV_MENU_PORTAL, 0, 0, 0);
    nav_state_t mi = st(NAV_MENU, NAV_MENU_INFO, 0, 0, 0);
    nav_state_t m2 = st(NAV_MENU, NAV_MENU_BACK, 0, 0, 0);
    CHECK(NAV_MENU_ITEMS == 4 && NAV_MENU_RECORDINGS == 0 && NAV_MENU_PORTAL == 1
          && NAV_MENU_INFO == 2 && NAV_MENU_BACK == 3);
    CHECK(browse_nav_step(&m, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 1);
    CHECK(browse_nav_step(&m1, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 2);
    CHECK(browse_nav_step(&mi, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 3);
    CHECK(browse_nav_step(&m2, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 0);  // wrap
    CHECK(browse_nav_step(&m, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_LOAD_LIST && c.screen == NAV_LIST
          && c.list_sel == 0 && c.list_first == 0);
    CHECK(browse_nav_step(&m1, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_INFO && c.screen == NAV_INFO
          && c.menu_sel == NAV_MENU_PORTAL && c.info_page == 0);
    CHECK(browse_nav_step(&mi, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_INFO && c.screen == NAV_INFO
          && c.menu_sel == NAV_MENU_INFO && c.info_page == 0);
    // vstup vzdy na textovou stranku, i kdyz minule zustala otevrena stranka s QR
    nav_state_t m1q = m1;
    m1q.info_page = 1;
    CHECK(browse_nav_step(&m1q, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_INFO && c.info_page == 0);
    CHECK(browse_nav_step(&m2, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&m, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&m, NAV_IN_GO_HOME, 6, &c) == NAV_ACT_SHOW_HOME);
    CHECK(browse_nav_step(&m, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LABEL_ONLY && c.screen == NAV_MENU);
    // vyber mimo rozsah (poskozeny stav) se chova jako Zpet, nikdy neotevre INFO ani seznam
    nav_state_t bad = st(NAV_MENU, 7, 0, 0, 0);
    CHECK(browse_nav_step(&bad, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
}

static void test_info(void)
{
    // obrazovka Portal: PWR goes back to MENU (the cursor stays on Portal)
    nav_state_t c, i = st(NAV_INFO, NAV_MENU_PORTAL, 3, 2, 9);
    CHECK(browse_nav_step(&i, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_MENU && c.screen == NAV_MENU
          && c.menu_sel == NAV_MENU_PORTAL);
    // Info: PWR zpet na polozku Info
    nav_state_t ii = st(NAV_INFO, NAV_MENU_INFO, 0, 0, 0);
    CHECK(browse_nav_step(&ii, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_MENU && c.screen == NAV_MENU
          && c.menu_sel == NAV_MENU_INFO);
    // down switches the pages: text -> QR 1 -> QR 2 -> text
    CHECK(browse_nav_step(&i, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_INFO && c.screen == NAV_INFO
          && c.info_page == 1);
    nav_state_t q = c;
    CHECK(browse_nav_step(&q, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_INFO && c.screen == NAV_INFO
          && c.info_page == 2);
    nav_state_t q2 = c;
    CHECK(browse_nav_step(&q2, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_INFO && c.screen == NAV_INFO
          && c.info_page == 0);
    CHECK(NAV_INFO_PAGES == 3);
    CHECK(browse_nav_step(&q2, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_MENU && c.screen == NAV_MENU);
    // ze stranky s QR: PWR zpet do MENU, dvojklik domu
    CHECK(browse_nav_step(&q, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_SHOW_MENU && c.screen == NAV_MENU);
    CHECK(browse_nav_step(&q, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&q, NAV_IN_GO_HOME, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&q, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LABEL_ONLY && c.info_page == 1);
    CHECK(browse_nav_step(&i, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    CHECK(browse_nav_step(&i, NAV_IN_GO_HOME, 6, &c) == NAV_ACT_SHOW_HOME && c.screen == NAV_HOME);
    // zmena rezimu na INFO: jen titulek, obrazovka zustava (zadny seznam se nenacita)
    CHECK(browse_nav_step(&i, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LABEL_ONLY && c.screen == NAV_INFO
          && c.list_sel == 3 && c.list_first == 2);
}

static void test_list(void)
{
    nav_state_t c, l = st(NAV_LIST, 0, 0, 0, 10);
    // 9x down: kurzor 1..9, okno drzi kurzor
    nav_state_t cur = l;
    for (int i = 1; i <= 9; i++) {
        CHECK(browse_nav_step(&cur, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_LIST);
        CHECK(c.list_sel == i && c.list_first <= i && i < c.list_first + 6);
        cur = c;
    }
    CHECK(browse_nav_step(&cur, NAV_IN_DOWN, 6, &c) == NAV_ACT_SHOW_LIST && c.list_sel == 0 && c.list_first == 0);
    CHECK(browse_nav_step(&l, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_OPEN_DETAIL && c.screen == NAV_DETAIL && c.list_sel == 0);
    CHECK(browse_nav_step(&l, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_SHOW_HOME);
    // prazdny seznam: A/dolu nic, A-double domu
    nav_state_t e = st(NAV_LIST, 0, 0, 0, 0);
    CHECK(browse_nav_step(&e, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_NONE);
    CHECK(browse_nav_step(&e, NAV_IN_DOWN, 6, &c) == NAV_ACT_NONE);
    CHECK(browse_nav_step(&e, NAV_IN_A_DOUBLE, 6, &c) == NAV_ACT_SHOW_HOME);
}

static void test_detail(void)
{
    nav_state_t c, d = st(NAV_DETAIL, 0, 7, 2, 10);
    CHECK(browse_nav_step(&d, NAV_IN_A_CLICK, 6, &c) == NAV_ACT_LOAD_LIST && c.screen == NAV_LIST
          && c.list_sel == 7 && c.list_first == 2);   // navrat na stejnou polozku
    // Review Focus 1: opakovane stisky dolu = opakovane DETAIL_DOWN, stav se nemeni
    // (posun drzi mode_tasks detail_state, commit az po renderu)
    for (int i = 0; i < 5; i++) {
        CHECK(browse_nav_step(&d, NAV_IN_DOWN, 6, &c) == NAV_ACT_DETAIL_DOWN && c.screen == NAV_DETAIL);
    }
    CHECK(browse_nav_step(&d, NAV_IN_GO_HOME, 6, &c) == NAV_ACT_SHOW_HOME);
}

static void test_set_mode_matrix(void)
{
    nav_state_t c;
    nav_state_t l = st(NAV_LIST, 0, 5, 2, 10);
    CHECK(browse_nav_step(&l, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LOAD_LIST && c.screen == NAV_LIST
          && c.list_sel == 0 && c.list_first == 0);
    nav_state_t d = st(NAV_DETAIL, 0, 5, 2, 10);
    CHECK(browse_nav_step(&d, NAV_IN_SET_MODE, 6, &c) == NAV_ACT_LOAD_LIST && c.screen == NAV_LIST
          && c.list_sel == 0 && c.list_first == 0);
}

static void test_up(void)
{
    nav_state_t c, h = st(NAV_HOME, 0, 0, 0, 0);
    CHECK(browse_nav_step(&h, NAV_IN_UP, 6, &c) == NAV_ACT_NONE && c.screen == NAV_HOME);
    // menu: 0 -> 3 (wrap) -> 2
    nav_state_t m = st(NAV_MENU, 0, 0, 0, 0);
    CHECK(browse_nav_step(&m, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 3);
    m = c;
    CHECK(browse_nav_step(&m, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_MENU && c.menu_sel == 2);
    // list: from the first item to the last one, then back up with the window following
    nav_state_t cur = st(NAV_LIST, 0, 0, 0, 10);
    for (int i = 9; i >= 0; i--) {
        CHECK(browse_nav_step(&cur, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_LIST);
        CHECK(c.list_sel == i && c.list_first <= i && i < c.list_first + 6);
        cur = c;
    }
    CHECK(cur.list_first == 0);
    nav_state_t one = st(NAV_LIST, 0, 0, 0, 1);
    CHECK(browse_nav_step(&one, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_LIST && c.list_sel == 0);
    nav_state_t e = st(NAV_LIST, 0, 0, 0, 0);
    CHECK(browse_nav_step(&e, NAV_IN_UP, 6, &c) == NAV_ACT_NONE);
    // info: 2 -> 1 -> 0 -> last page (the executor knows how many there are)
    nav_state_t i = st(NAV_INFO, NAV_MENU_PORTAL, 0, 0, 0);
    i.info_page = 2;
    CHECK(browse_nav_step(&i, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_INFO && c.info_page == 1);
    i.info_page = 0;
    CHECK(browse_nav_step(&i, NAV_IN_UP, 6, &c) == NAV_ACT_SHOW_INFO && c.info_page == NAV_INFO_LAST);
    nav_state_t d = st(NAV_DETAIL, 0, 7, 2, 10);
    CHECK(browse_nav_step(&d, NAV_IN_UP, 6, &c) == NAV_ACT_DETAIL_UP && c.screen == NAV_DETAIL
          && c.list_sel == 7);
}

static void test_info_page(void)
{
    // no QR code (Info), one (Portal), two (setup mode)
    for (int qr = 0; qr <= 2; qr++) {
        CHECK(browse_info_page(0, qr) == 0);
        CHECK(browse_info_page(NAV_INFO_LAST, qr) == qr);
        CHECK(browse_info_page(qr, qr) == qr);
        CHECK(browse_info_page(qr + 1, qr) == 0);
    }
}

static void test_side_button(void)
{
    // left-handed: +/KEY is the top button; right-handed: turned over, it is the bottom one
    CHECK(browse_side_input(true, true) == NAV_IN_UP);
    CHECK(browse_side_input(false, true) == NAV_IN_DOWN);
    CHECK(browse_side_input(true, false) == NAV_IN_DOWN);
    CHECK(browse_side_input(false, false) == NAV_IN_UP);
}

int main(void)
{
    test_up();
    test_info_page();
    test_side_button();
    test_home();
    test_menu();
    test_info();
    test_list();
    test_detail();
    test_set_mode_matrix();
    if (fails) {
        printf("test_browse_nav: %d FAIL\n", fails);
        return 1;
    }
    printf("test_browse_nav: OK\n");
    return 0;
}

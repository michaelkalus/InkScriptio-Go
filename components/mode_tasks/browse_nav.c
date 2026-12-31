// browse_nav - cisty navigacni automat (viz browse_nav.h, spec T5b).
#include "browse_nav.h"
#include "browse_util.h"

static void to_list_top(nav_state_t *c)
{
    c->screen = NAV_LIST;
    c->list_sel = 0;
    c->list_first = 0;
    c->list_total = 0;
}

nav_input_t browse_side_input(bool is_plus, bool left_handed)
{
    return is_plus == left_handed ? NAV_IN_UP : NAV_IN_DOWN;
}

int browse_info_page(int page, int qr_n)
{
    if (page == NAV_INFO_LAST) {
        return qr_n;
    }
    return (page >= 1 && page <= qr_n) ? page : 0;
}

nav_action_t browse_nav_step(const nav_state_t *cur, nav_input_t in, int list_rows,
                             nav_state_t *cand)
{
    *cand = *cur;
    if (in == NAV_IN_GO_HOME || in == NAV_IN_A_DOUBLE) {
        if (cur->screen == NAV_HOME) {
            return NAV_ACT_NONE;
        }
        cand->screen = NAV_HOME;
        return NAV_ACT_SHOW_HOME;
    }
    if (in == NAV_IN_SET_MODE) {
        // Matice (spec kolo 5): LIST/DETAIL -> novy seznam noveho prefixu od zacatku;
        // HOME/MENU -> jen titulek rezimu (seznam se nacte az pri vstupu).
        if (cur->screen == NAV_LIST || cur->screen == NAV_DETAIL) {
            to_list_top(cand);
            return NAV_ACT_LOAD_LIST;
        }
        return NAV_ACT_LABEL_ONLY;
    }
    switch (cur->screen) {
    case NAV_HOME:
        if (in == NAV_IN_A_CLICK) {
            cand->screen = NAV_MENU;
            cand->menu_sel = 0;
            return NAV_ACT_SHOW_MENU;
        }
        return NAV_ACT_NONE;
    case NAV_MENU:
        if (in == NAV_IN_DOWN) {
            cand->menu_sel = (cur->menu_sel + 1) % NAV_MENU_ITEMS;
            return NAV_ACT_SHOW_MENU;
        }
        if (in == NAV_IN_UP) {
            cand->menu_sel = (cur->menu_sel + NAV_MENU_ITEMS - 1) % NAV_MENU_ITEMS;
            return NAV_ACT_SHOW_MENU;
        }
        if (in == NAV_IN_A_CLICK) {
            if (cur->menu_sel == NAV_MENU_RECORDINGS) {
                to_list_top(cand);
                return NAV_ACT_LOAD_LIST;
            }
            if (cur->menu_sel == NAV_MENU_PORTAL || cur->menu_sel == NAV_MENU_INFO) {
                cand->screen = NAV_INFO;
                cand->info_page = 0;
                return NAV_ACT_SHOW_INFO;
            }
            cand->screen = NAV_HOME;
            return NAV_ACT_SHOW_HOME;
        }
        return NAV_ACT_NONE;
    case NAV_LIST:
        if (cur->list_total <= 0) {
            return NAV_ACT_NONE;
        }
        if (in == NAV_IN_DOWN || in == NAV_IN_UP) {
            int step = (in == NAV_IN_DOWN) ? 1 : cur->list_total - 1;
            cand->list_sel = (cur->list_sel + step) % cur->list_total;
            cand->list_first = browse_list_first(cur->list_total, cand->list_sel, list_rows,
                                                 cur->list_first);
            return NAV_ACT_SHOW_LIST;
        }
        if (in == NAV_IN_A_CLICK) {
            cand->screen = NAV_DETAIL;
            return NAV_ACT_OPEN_DETAIL;
        }
        return NAV_ACT_NONE;
    case NAV_INFO:
        if (in == NAV_IN_A_CLICK) {
            cand->screen = NAV_MENU;   // menu_sel zustava na polozce, ze ktere se prislo
            return NAV_ACT_SHOW_MENU;
        }
        if (in == NAV_IN_DOWN) {
            cand->info_page = (cur->info_page + 1) % NAV_INFO_PAGES;   // text -> QR -> (QR) -> text
            return NAV_ACT_SHOW_INFO;
        }
        if (in == NAV_IN_UP) {
            cand->info_page = cur->info_page > 0 ? cur->info_page - 1 : NAV_INFO_LAST;
            return NAV_ACT_SHOW_INFO;
        }
        return NAV_ACT_NONE;
    case NAV_DETAIL:
        if (in == NAV_IN_A_CLICK) {
            cand->screen = NAV_LIST;   // stejny list_sel/list_first, seznam se nacte znovu
            return NAV_ACT_LOAD_LIST;
        }
        if (in == NAV_IN_DOWN) {
            return NAV_ACT_DETAIL_DOWN;
        }
        if (in == NAV_IN_UP) {
            return NAV_ACT_DETAIL_UP;
        }
        return NAV_ACT_NONE;
    }
    return NAV_ACT_NONE;
}

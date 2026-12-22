// Host test logiky zhasinani displeje pri nahravani (rec_screen).
#include <stdio.h>
#include "rec_screen.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define S(x) ((int64_t)(x) * 1000000)

static void test_idle_never_off(void)
{
    rec_screen_t s = { 0 };
    CHECK(!rec_screen_tick(&s, S(100000)) && !s.off);
    CHECK(!rec_screen_button(&s, S(100001), false));     // mimo nahravani stisk projde
}

static void test_off_after_timeout(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(500));
    CHECK(!rec_screen_tick(&s, S(515) - 1) && !s.off);
    CHECK(rec_screen_tick(&s, S(515)) && s.off);
    CHECK(!rec_screen_tick(&s, S(516)) && s.off);        // zmena se hlasi jen jednou
}

static void test_press_when_lit_extends(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(0));
    CHECK(!rec_screen_button(&s, S(10), false));         // sviti -> stisk normalne projde
    CHECK(!rec_screen_tick(&s, S(24)));
    CHECK(rec_screen_tick(&s, S(25)));
}

static void test_press_when_dark_only_wakes(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15)));
    CHECK(rec_screen_button(&s, S(60), false) && !s.off);   // spolknuto, sviti
    CHECK(!rec_screen_button(&s, S(61), false));            // dalsi stisk uz projde
    CHECK(!rec_screen_tick(&s, S(75)));
    CHECK(rec_screen_tick(&s, S(76)) && s.off);
}

static void test_stop_press_passes_in_dark(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15)));
    CHECK(!rec_screen_button(&s, S(60), true) && !s.off);   // stop projde a rozsviti
    CHECK(!rec_screen_tick(&s, S(60)));
}

static void test_stop_lights_up(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15)));
    rec_screen_stop(&s);                                    // i konec kvuli chybe
    CHECK(!s.off && !rec_screen_tick(&s, S(9999)));
}

static void test_wake(void)
{
    rec_screen_t s = { 0 };
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15)));
    rec_screen_wake(&s, S(60));
    CHECK(!s.off && !rec_screen_tick(&s, S(74)) && rec_screen_tick(&s, S(75)));
}

int main(void)
{
    test_wake();
    test_idle_never_off();
    test_off_after_timeout();
    test_press_when_lit_extends();
    test_press_when_dark_only_wakes();
    test_stop_press_passes_in_dark();
    test_stop_lights_up();
    printf(fails ? "rec_screen: %d FAIL\n" : "rec_screen: OK\n", fails);
    return fails ? 1 : 0;
}

// Host test logiky zhasinani displeje pri nahravani (rec_screen).
#include <stdio.h>
#include "rec_screen.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define S(x) ((int64_t)(x) * 1000000)

static rec_screen_t fresh(void)
{
    rec_screen_t s;
    rec_screen_init(&s, 0, S(15), S(60));
    return s;
}

static void test_idle_never_off(void)
{
    rec_screen_t s;
    rec_screen_init(&s, 0, 0, 0);                        // 0 = nezhasinat
    CHECK(!rec_screen_tick(&s, S(100000), false) && !s.off);
    CHECK(!rec_screen_button(&s, S(100001), false));     // sviti -> stisk projde
    rec_screen_start(&s, S(100002));
    CHECK(!rec_screen_tick(&s, S(200000), false) && !s.off);
}

static void test_off_after_timeout(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(500));
    CHECK(!rec_screen_tick(&s, S(515) - 1, false) && !s.off);
    CHECK(rec_screen_tick(&s, S(515), false) && s.off);
    CHECK(!rec_screen_tick(&s, S(516), false) && s.off);        // zmena se hlasi jen jednou
}

static void test_press_when_lit_extends(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(0));
    CHECK(!rec_screen_button(&s, S(10), false));         // sviti -> stisk normalne projde
    CHECK(!rec_screen_tick(&s, S(24), false));
    CHECK(rec_screen_tick(&s, S(25), false));
}

static void test_press_when_dark_only_wakes(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15), false));
    CHECK(rec_screen_button(&s, S(60), false) && !s.off);   // spolknuto, sviti
    CHECK(!rec_screen_button(&s, S(61), false));            // dalsi stisk uz projde
    CHECK(!rec_screen_tick(&s, S(75), false));
    CHECK(rec_screen_tick(&s, S(76), false) && s.off);
}

static void test_stop_press_passes_in_dark(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15), false));
    CHECK(!rec_screen_button(&s, S(60), true) && !s.off);   // stop projde a rozsviti
    CHECK(!rec_screen_tick(&s, S(60), false));
}

static void test_stop_lights_up(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15), false));
    rec_screen_stop(&s, S(100));                            // i konec kvuli chybe
    CHECK(!s.off && !rec_screen_tick(&s, S(159), false));
    CHECK(rec_screen_tick(&s, S(160), false) == REC_SCREEN_OFF);   // pak plati doba necinnosti
}

static void test_wake(void)
{
    rec_screen_t s = fresh();
    rec_screen_start(&s, S(0));
    CHECK(rec_screen_tick(&s, S(15), false));
    rec_screen_wake(&s, S(60));
    CHECK(!s.off && !rec_screen_tick(&s, S(74), false) && rec_screen_tick(&s, S(75), false));
}

static void test_idle(void)
{
    rec_screen_t s = fresh();
    CHECK(!rec_screen_tick(&s, S(59), false));
    CHECK(rec_screen_tick(&s, S(60), false) == REC_SCREEN_OFF && s.off);
    CHECK(rec_screen_button(&s, S(70), false) && !s.off);   // prvni stisk jen rozsviti
    CHECK(!rec_screen_button(&s, S(71), false));
    CHECK(rec_screen_tick(&s, S(131), false) == REC_SCREEN_OFF);
    CHECK(!rec_screen_button(&s, S(140), true) && !s.off);  // start nahravani jde i potme
    rec_screen_tick(&s, S(200), false);
    rec_screen_wake(&s, S(210));                            // upozorneni
    CHECK(!s.off && !rec_screen_tick(&s, S(269), false) && rec_screen_tick(&s, S(270), false));
}

static void test_hold(void)
{
    rec_screen_t s = fresh();
    CHECK(rec_screen_tick(&s, S(1000), true) == REC_SCREEN_KEEP && !s.off);
    CHECK(!rec_screen_tick(&s, S(1059), false));
    CHECK(rec_screen_tick(&s, S(1060), false) == REC_SCREEN_OFF);
    CHECK(rec_screen_tick(&s, S(1070), true) == REC_SCREEN_ON && !s.off);
    rec_screen_start(&s, S(1080));                          // pri nahravani neplati
    CHECK(rec_screen_tick(&s, S(1095), true) == REC_SCREEN_OFF);
}

int main(void)
{
    test_idle();
    test_hold();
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

// Host test zaznamu baterie: kdy psat radek a jak vypada.
#include <stdio.h>
#include <string.h>
#include "batlog_core.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define S(x) ((int64_t)(x) * 1000000)

static void test_due(void)
{
    batlog_t b = { 0 };
    CHECK(batlog_due(&b, S(1)) == NULL);                  // nenahrava se
    batlog_begin(&b, "/sdcard/rec_0052.wav", S(100));
    CHECK(strcmp(b.name, "rec_0052.wav") == 0);
    const char *e = batlog_due(&b, S(101));
    CHECK(e != NULL && strcmp(e, "start") == 0);
    CHECK(batlog_due(&b, S(103)) == NULL);
    CHECK(batlog_due(&b, S(159)) == NULL);
    e = batlog_due(&b, S(160));
    CHECK(e != NULL && strcmp(e, "run") == 0);
    // Ticky po 2 s nesmi interval posouvat: radek ve 221 -> dalsi ve 280, ne 281.
    CHECK(batlog_due(&b, S(219)) == NULL);
    CHECK(batlog_due(&b, S(221)) != NULL);
    CHECK(batlog_due(&b, S(280)) != NULL);
    // Po vypadku ticku jen jeden radek, ne dohaneni.
    CHECK(batlog_due(&b, S(1000)) != NULL);
    CHECK(batlog_due(&b, S(1002)) == NULL);
}

static void test_format(void)
{
    char l[BATLOG_LINE_MAX];
    batlog_t b = { 0 };
    batlog_begin(&b, "rec_0001.wav", S(10));
    CHECK(batlog_format(&b, l, sizeof(l), "2026-12-22T17:30:00Z", "run", S(130), 3912, false, true));
    CHECK(strcmp(l, "2026-12-22T17:30:00Z,rec_0001.wav,run,120,3912,0,0\n") == 0);
    CHECK(batlog_format(&b, l, sizeof(l), "", "end", S(131), 4001, true, false));
    CHECK(strcmp(l, ",rec_0001.wav,end,121,4001,1,1\n") == 0);
    CHECK(!batlog_format(&b, l, 10, "", "end", S(131), 4001, true, false));   // nevejde se
}

int main(void)
{
    test_due();
    test_format();
    printf(fails ? "batlog_core: %d FAIL\n" : "batlog_core: OK\n", fails);
    return fails ? 1 : 0;
}

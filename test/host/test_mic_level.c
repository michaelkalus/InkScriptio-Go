// Host test urovne mikrofonu a varovani.
#include <math.h>
#include <stdio.h>
#include "mic_level.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define MS 128
#define N 2048

static int16_t b[N];
static void sine(double amp, double dc) { for (int i = 0; i < N; i++) b[i] = (int16_t)lround(dc + amp * sin(i * 2 * 3.14159265358979 * 32 / N)); }

static int feed(mic_monitor_t *m, int ms, int peak, int rms)
{
    int woke = 0;
    for (int t = 0; t < ms; t += MS) woke += mic_monitor_feed(m, peak, rms, MS);
    return woke;
}

int main(void)
{
    int p, r;
    sine(32767, 0); mic_level_measure(b, N, &p, &r); CHECK(p == 0 && r == -3);
    sine(3276.7, 0); mic_level_measure(b, N, &p, &r); CHECK(p == -20 && r == -23);
    sine(0, 0); mic_level_measure(b, N, &p, &r); CHECK(p == MIC_DB_MIN && r == MIC_DB_MIN);
    sine(0, 1000); mic_level_measure(b, N, &p, &r); CHECK(r == MIC_DB_MIN);      // jen posun nuly = ticho
    for (int i = 0; i < N; i++) b[i] = -32768;
    mic_level_measure(b, N, &p, &r); CHECK(p == 0);
    mic_level_measure(b, 0, &p, &r); CHECK(p == MIC_DB_MIN && r == MIC_DB_MIN);

    mic_monitor_t m;
    mic_monitor_init(&m);
    CHECK(feed(&m, 5000, -58, -60) == 0 && m.warn == MIC_WARN_NONE);
    CHECK(feed(&m, 14000, -58, -60) == 0 && m.warn == MIC_WARN_SILENCE);         // napis driv, bez buzeni
    CHECK(feed(&m, 2000, -58, -60) == 1 && m.warn == MIC_WARN_SILENCE);          // prave jednou
    CHECK(feed(&m, 600000, -58, -60) == 0 && m.warn == MIC_WARN_SILENCE);
    CHECK(!mic_monitor_feed(&m, -30, -40, MS) && m.warn == MIC_WARN_NONE);       // zvuk zpet
    CHECK(feed(&m, 21000, -58, -60) == 1);                                       // dalsi ticho hlasi znovu
    mic_monitor_init(&m);
    for (int i = 0; i < 20; i++) { CHECK(feed(&m, 15000, -58, -60) == 0); mic_monitor_feed(&m, -30, -50, MS); }
    CHECK(m.warn == MIC_WARN_NONE);                                              // pauzy v reci

    mic_monitor_init(&m);                                                        // jedna rana nevadi
    mic_monitor_feed(&m, 0, -10, MS); mic_monitor_feed(&m, 0, -10, MS);
    CHECK(m.warn == MIC_WARN_NONE);
    feed(&m, 2500, -20, -30);
    mic_monitor_feed(&m, 0, -10, MS); mic_monitor_feed(&m, 0, -10, MS);
    CHECK(m.warn == MIC_WARN_NONE);
    mic_monitor_feed(&m, -1, -10, MS);
    CHECK(m.warn == MIC_WARN_LOUD);
    feed(&m, 2500, -20, -30); CHECK(m.warn == MIC_WARN_LOUD);
    feed(&m, 1000, -20, -30); CHECK(m.warn == MIC_WARN_NONE);

    mic_monitor_init(&m);                                                        // znacka spicky
    mic_monitor_feed(&m, -10, -20, MS);
    feed(&m, 1300, -40, -45); CHECK(m.hold_db == -10);
    feed(&m, 400, -40, -45); CHECK(m.hold_db == -40);

    mic_monitor_init(&m);                                                        // hodnoceni
    CHECK(mic_monitor_rate(&m) == MIC_RATE_NONE);
    feed(&m, 6200, -50, -60); CHECK(mic_monitor_rate(&m) == MIC_RATE_NONE);      // ticho
    mic_monitor_feed(&m, 0, -24, MS); mic_monitor_feed(&m, -4, -28, MS);         // stisk tlacitka
    CHECK(mic_monitor_rate(&m) == MIC_RATE_NONE);
    for (int i = 0; i < 48; i++) mic_monitor_feed(&m, i % 3 ? -45 : -34, -48, MS);   // bezna rec
    CHECK(mic_monitor_rate(&m) == MIC_RATE_GOOD);
    for (int i = 0; i < 48; i++) mic_monitor_feed(&m, i % 16 ? -46 : 0, -52, MS);    // slaba rec a rany
    CHECK(mic_monitor_rate(&m) == MIC_RATE_WEAK);
    feed(&m, 6200, -50, -60); CHECK(mic_monitor_rate(&m) == MIC_RATE_NONE);      // stare se zapomene
    for (int i = 0; i < 48; i++) mic_monitor_feed(&m, i % 8 ? -47 : -40, i % 8 ? -57 : -53, MS);
    CHECK(mic_monitor_rate(&m) == MIC_RATE_WEAK);                                // sepot / z dalky
    feed(&m, 6200, -44, -59); CHECK(mic_monitor_rate(&m) == MIC_RATE_NONE);      // sum mistnosti

    mic_monitor_init(&m);                                                        // stisk pri sepotu
    for (int i = 0; i < 40; i++) mic_monitor_feed(&m, -46, i % 6 ? -59 : -56, MS);
    for (int i = 0; i < 4; i++) mic_monitor_feed(&m, -3, -25, MS);
    CHECK(mic_monitor_rate(&m) == MIC_RATE_GOOD);                                // takhle to klamalo
    mic_monitor_ignore(&m);
    mic_monitor_feed(&m, -5, -28, MS); mic_monitor_feed(&m, -5, -28, MS);        // dozvuk stisku
    CHECK(mic_monitor_rate(&m) != MIC_RATE_GOOD);
    for (int i = 0; i < 48; i++) mic_monitor_feed(&m, i % 3 ? -45 : -34, -48, MS);
    CHECK(mic_monitor_rate(&m) == MIC_RATE_GOOD);                                // rec potom plati

    printf(fails ? "mic_level: %d FAIL\n" : "mic_level: OK\n", fails);
    return fails ? 1 : 0;
}

// Host test procent baterie.
#include <stdio.h>
#include <stdlib.h>
#include "batt_pct.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

// Celonocni mereni 2026-12-23, vzorek po 20 minutach (syrove hodnoty z battery.csv).
static const int NIGHT[] = {
    4125, 4065, 4026, 3984, 3975, 3948, 3924, 3900, 3852, 3822, 3807, 3771, 3744,
    3699, 3672, 3648, 3618, 3588, 3582, 3555, 3528, 3510, 3486, 3453, 3423,
};
#define NIGHT_N ((int)(sizeof(NIGHT) / sizeof(NIGHT[0])))
#define NIGHT_MIN 494

static int feed(batt_pct_t *b, int n, int mv, bool chg)
{
    int r = -1;
    for (int i = 0; i < n; i++) { r = batt_pct_step(b, mv, chg); }
    return r;
}

int main(void)
{
    // krajni a namerene body, mezi nimi primka
    CHECK(batt_pct_curve(0) == 0 && batt_pct_curve(3390) == 0);
    CHECK(batt_pct_curve(3438) == 5 && batt_pct_curve(3537) == 20);
    CHECK(batt_pct_curve(3726) == 50 && batt_pct_curve(4008) == 90);
    CHECK(batt_pct_curve(4099) == 100 && batt_pct_curve(4100) == 100 && batt_pct_curve(4300) == 100);
    CHECK(batt_pct_curve(3687) == 45);

    // nikdy neklesa s rostoucim napetim a neskace
    for (int mv = 3300; mv < 4200; mv++) {
        int d = batt_pct_curve(mv + 1) - batt_pct_curve(mv);
        CHECK(d == 0 || d == 1);
    }

    // skutecna noc: udaj sedi se zbyvajicim casem na 4 body
    for (int i = 0; i < NIGHT_N; i++) {
        int left = (NIGHT_MIN - i * 20) * 100 / NIGHT_MIN;
        CHECK(abs(batt_pct_curve(NIGHT[i]) - left) <= 4);
    }

    // prvni vzorek plati hned, sum +-6 mV udajem nehyba vic nez o 1
    batt_pct_t b = { 0 };
    CHECK(batt_pct_step(&b, 3726, false) == 50);
    for (int i = 0; i < 300; i++) {
        int p = batt_pct_step(&b, 3726 + ((i % 3) - 1) * 6, false);
        CHECK(p == 50 || p == 49);
    }
    // kratky propad pri WiFi
    CHECK(batt_pct_step(&b, 3640, false) >= 48);

    // na baterii: maly navrat nahoru se neukaze, velky ano
    b = (batt_pct_t){ 0 };
    feed(&b, 1, 3726, false);
    CHECK(feed(&b, 200, 3743, false) == 50);
    CHECK(feed(&b, 200, 3813, false) >= 58);
    // dolu hned
    CHECK(feed(&b, 200, 3648, false) == 40);

    // pripojeni kabelu (zmereno: 84 %, pak 4,10-4,12 V): zadny skok na 99
    b = (batt_pct_t){ 0 };
    CHECK(batt_pct_step(&b, 3972, false) == 84);
    CHECK(batt_pct_step(&b, 4100, true) == 85);
    CHECK(feed(&b, 200, 4110, true) <= 88);
    int before = b.shown;
    CHECK(feed(&b, 200, 4000, true) == before);         // pri nabijeni neklesa
    CHECK(feed(&b, 200, 4300, true) == 99);
    CHECK(batt_pct_step(&b, 4115, false) == 100);       // dobito
    // nizsi odhad po pripojeni udaj nesnizi
    b = (batt_pct_t){ 0 };
    CHECK(batt_pct_step(&b, 3972, false) == 84 && batt_pct_step(&b, 4050, true) == 84);
    // start zarizeni uz na kabelu
    b = (batt_pct_t){ 0 };
    CHECK(batt_pct_step(&b, 4110, true) == 87);

    // vybita baterie ukaze 1, chyba mereni 0, pak se zacina znovu
    CHECK(feed(&b, 200, 3300, false) == 1);
    CHECK(batt_pct_step(&b, 0, false) == 0);
    CHECK(batt_pct_step(&b, 3948, false) == 80);

    if (fails == 0) { printf("batt_pct: OK\n"); }
    return fails ? 1 : 0;
}

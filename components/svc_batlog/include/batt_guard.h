// batt_guard - kdy ukoncit nahravku kvuli vybite baterii (cista logika).
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Opatrny odhad, upresnit podle battery.csv. Regulator 3,3 V potrebuje rezervu.
#define BATT_GUARD_LOW_MV    3400
#define BATT_GUARD_SAMPLES   15      // po ~2 s = 30 s (kratky propad pri WiFi nevadi)
#define BATT_GUARD_VALID_MV  2500    // nize = baterie neni / chyba mereni

typedef struct {
    int low;            // kolik vzorku za sebou je pod mezi
    uint32_t gen;       // ktere nahravky se pocitani tyka
} batt_guard_t;

// Volat s kazdym vzorkem. true = nahravku `gen` hned ukoncit.
bool batt_guard_sample(batt_guard_t *g, bool recording, uint32_t gen, int mv, bool charging);

// batt_pct - procenta baterie z napeti (cista logika).
//
// Krivka je z mereni 2026-12-23: 8 h 15 min nepretrziteho nahravani na baterii,
// zhasnuty displej, jeden kus. Procenta = zbyvajici cas nahravani, ne naboj.
#pragma once

#include <stdbool.h>

#define BATT_PCT_VALID_MV   2500    // nize = baterie neni / chyba mereni
#define BATT_PCT_AVG        16      // prumer pres ~16 vzorku po 2 s
#define BATT_PCT_BACK       3       // o kolik se udaj smi vratit proti smeru

typedef struct {
    float avg_mv;       // 0 = jeste zadny vzorek
    int shown;          // posledni vracena hodnota
    bool charging;
} batt_pct_t;

// Napeti -> 0-100 % (linearne mezi namerenymi body).
int batt_pct_curve(int mv);

// Volat s kazdym vzorkem, vraci hodnotu na displej:
//   0 = neplatne mereni, jinak 1-100 (pri nabijeni nejvys 99, napeti je zvednute).
// Na baterii udaj klesa plynule a nahoru jde az o BATT_PCT_BACK; pri nabijeni naopak.
// Pripojeni nebo odpojeni nabijecky zacina od noveho vzorku.
int batt_pct_step(batt_pct_t *b, int mv, bool charging);

// batt_pct - procenta baterie z napeti (cista logika).
//
// Krivka je z mereni 2026-12-23: 8 h 15 min nepretrziteho nahravani na baterii,
// zhasnuty displej, jeden kus. Procenta = zbyvajici cas nahravani, ne naboj.
#pragma once

#include <stdbool.h>

#define BATT_PCT_VALID_MV   2500    // nize = baterie neni / chyba mereni
#define BATT_PCT_AVG        16      // prumer pres ~16 vzorku po 2 s
#define BATT_PCT_BACK       3       // na baterii: o kolik se udaj smi vratit nahoru
// Nabijecka napeti zveda: 84 % (3,97 V) ukazovalo na kabelu 4,10-4,12 V
// (zmereno 2026-12-24, jeden bod - pri nabijeni je udaj jen odhad).
#define BATT_PCT_CHARGE_MV  120

typedef struct {
    float avg_mv;       // 0 = jeste zadny vzorek
    int shown;          // posledni vracena hodnota
    bool charging;
} batt_pct_t;

// Napeti -> 0-100 % (linearne mezi namerenymi body).
int batt_pct_curve(int mv);

// Volat s kazdym vzorkem, vraci hodnotu na displej:
//   0 = neplatne mereni, jinak 1-100 (pri nabijeni nejvys 99, napeti je zvednute).
// Na baterii udaj klesa plynule a nahoru jde az o BATT_PCT_BACK. Pri nabijeni
// jen roste, a to od hodnoty pred pripojenim. Odpojeni zacina od noveho vzorku.
int batt_pct_step(batt_pct_t *b, int mv, bool charging);

// rec_screen - cista logika zhasinani displeje pri nahravani (bez ESP-IDF).
// Casy jsou v mikrosekundach od startu (esp_timer). Zamykani resi volajici.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define REC_SCREEN_TIMEOUT_US  (15 * 1000000LL)

typedef struct {
    bool recording;
    bool off;
    int64_t last_us;    // zacatek nahravky / posledni stisk
} rec_screen_t;

void rec_screen_start(rec_screen_t *s, int64_t now_us);
void rec_screen_stop(rec_screen_t *s);

// Stisk tlacitka: rozsviti a prodlouzi cas. true = stisk jen budil displej,
// volajici ho nema dal zpracovat. is_stop (dlouhy stisk PWR) projde vzdy.
bool rec_screen_button(rec_screen_t *s, int64_t now_us, bool is_stop);

// Rozsvitit kvuli upozorneni (mimo nahravani nic nedela).
void rec_screen_wake(rec_screen_t *s, int64_t now_us);

// true = displej ma prave ted zhasnout (hlasi se jednou).
bool rec_screen_tick(rec_screen_t *s, int64_t now_us);

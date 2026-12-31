// rec_screen - cista logika zhasinani displeje pri nahravani i pri necinnosti
// (bez ESP-IDF). Casy jsou v mikrosekundach od startu (esp_timer). Zamykani
// resi volajici.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int64_t rec_us;     // zhasnout pri nahravani po teto dobe, 0 = nikdy
    int64_t idle_us;    // totez mimo nahravani
    bool recording;
    bool off;
    int64_t last_us;    // zacatek/konec nahravky, posledni stisk nebo upozorneni
} rec_screen_t;

typedef enum { REC_SCREEN_KEEP = 0, REC_SCREEN_OFF, REC_SCREEN_ON } rec_screen_act_t;

void rec_screen_init(rec_screen_t *s, int64_t now_us, int64_t rec_us, int64_t idle_us);
void rec_screen_start(rec_screen_t *s, int64_t now_us);
void rec_screen_stop(rec_screen_t *s, int64_t now_us);

// Stisk tlacitka: rozsviti a prodlouzi cas. true = stisk jen budil displej,
// volajici ho nema dal zpracovat. is_rec (dlouhy stisk PWR) projde vzdy.
bool rec_screen_button(rec_screen_t *s, int64_t now_us, bool is_rec);

// Rozsvitit kvuli upozorneni.
void rec_screen_wake(rec_screen_t *s, int64_t now_us);

// Co ma displej prave ted udelat (zmena se hlasi jednou). hold = obrazovka,
// ktera ma zustat videt (nastaveni WiFi, QR kod); pri nahravani neplati.
rec_screen_act_t rec_screen_tick(rec_screen_t *s, int64_t now_us, bool hold);

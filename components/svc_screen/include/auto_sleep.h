// auto_sleep - kdy zarizeni samo uspat (cista logika, bez ESP-IDF).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AUTO_SLEEP_CLEAR_US     (30 * 1000000LL)        // klid pred uspanim (napr. po odeslani)
#define AUTO_SLEEP_LOW_BATT_US  (60 * 1000000LL)        // po ukonceni nahravky slabou baterii
#define AUTO_SLEEP_WAIT_MAX_US  (60 * 60 * 1000000LL)   // dele na prepis neceka

typedef struct {
    int64_t now_us;
    int64_t activity_us;    // posledni stisk, konec nahravky nebo pouziti portalu
    int64_t timeout_us;     // 0 = vypnuto (slaba baterie plati i tak)
    bool busy;              // nahrava se nebo bezi krok fronty (odesilani)
    bool waiting;           // ceka se na prepis
    bool charging;
    bool low_batt;
} auto_sleep_in_t;

typedef struct {
    int64_t clear_us;       // od kdy uspani nic nebrani
    int64_t charge_us;      // naposledy na nabijecce (odpojeni = nova necinnost)
} auto_sleep_t;

// Volat pravidelne. true = uspat; kdyz to nevyjde, ozve se znovu za 30 s.
bool auto_sleep_step(auto_sleep_t *s, const auto_sleep_in_t *in);

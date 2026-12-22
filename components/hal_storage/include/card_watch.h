// card_watch - co se deje s SD kartou za chodu (cista logika, bez ESP-IDF).
//
// Vracena karta se nepripojuje pod bezicimi soubory: zarizeni se restartuje a
// start udela vse potrebne (nastaveni, zachrana nahravky, fronta).
#pragma once

#include <stdbool.h>

#define CARD_WATCH_LOST_SAMPLES    3   // jeden neuspesny dotaz jeste nic neznamena
#define CARD_WATCH_RETURN_SAMPLES  2   // karta musi drzet, ne jen skrtnout

typedef enum {
    CARD_SAMPLE_ALIVE = 0,   // pripojena karta odpovida
    CARD_SAMPLE_PRESENT,     // karta v slotu odpovida, ale neni pripojena
    CARD_SAMPLE_ABSENT,      // nic neodpovida
} card_sample_t;

typedef enum {
    CARD_OK = 0,
    CARD_MISSING,
    CARD_UNREADABLE,         // je tam od startu, ale pripojit nesla (format, vada)
} card_state_t;

typedef struct {
    card_state_t state;
    bool gone;               // od startu aspon jednou opravdu chybela
    int absent;
    int present;
} card_watch_t;

void card_watch_init(card_watch_t *w, bool mounted);

// Zpracuje vzorek. true = karta se vratila, zarizeni ma restartovat.
// Nectelna karta (CARD_UNREADABLE) restart nevyvola, jinak by se tocil dokola.
bool card_watch_step(card_watch_t *w, card_sample_t s);

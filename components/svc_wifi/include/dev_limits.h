// dev_limits - ciselna nastaveni zarizeni z /sdcard/device.txt (cista
// logika). Jedno misto pro klice, vychozi hodnoty a rozsahy: cte ho main pri
// bootu i formular web portalu.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    LIMIT_REC_GAIN = 0,   // recording gain (dB)
    LIMIT_REC_MAX,        // nejdelsi nahravka (min)
    LIMIT_REC_SCREEN,     // zhasnuti displeje pri nahravani (s)
    LIMIT_IDLE_SCREEN,    // zhasnuti displeje pri necinnosti (s)
    LIMIT_SLEEP,          // automaticke uspani (min)
    LIMIT_COUNT
} limit_id_t;

typedef struct {
    const char *key;      // klic v device.txt i jmeno pole formulare
    const char *label;    // label in the form; the texts go through i18n_tr()
    const char *hint;
    const char *error;    // hlaska pri neplatne hodnote
    int def, min, max;
    bool zero_off;        // 0 = vypnuto
} limit_desc_t;

extern const limit_desc_t dev_limits[LIMIT_COUNT];

// Cele cislo v rozsahu (nebo 0, kdyz smi vypinat). Za hodnotou smi byt mezery a
// komentar od '#'. -1 = neplatne.
int dev_limit_parse(limit_id_t id, const char *s);

// Ucinna hodnota z obsahu device.txt; chybejici nebo neplatna = vychozi.
int dev_limit_get(limit_id_t id, const char *cfg, size_t len);

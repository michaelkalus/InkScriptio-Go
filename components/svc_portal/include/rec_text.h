// rec_text - prace s textem prepisu pro web portal (ciste C, host test).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define REC_QUERY_MAX 64

// Hledani po blocich, bez ohledu na velikost pismen a diakritiku ("novak" najde
// i tvar s diakritikou). Rada bilych znaku plati za jednu mezeru. Nezalezi na hranici bloku.
typedef struct {
    char    pat[REC_QUERY_MAX + 1];
    uint8_t fail[REC_QUERY_MAX + 1];
    uint8_t len;
    uint8_t pos;        // kolik znaku vzoru uz sedi
    uint8_t lead;       // cekajici prvni bajt dvoubajtoveho znaku, 0 = zadny
    bool    space;      // posledni byla mezera
} rec_find_t;

// false = po uprave kratsi nez 2 znaky, nebo delsi nez REC_QUERY_MAX bajtu.
bool rec_find_init(rec_find_t *f, const char *query);
void rec_find_reset(rec_find_t *f);     // pred dalsim souborem
bool rec_find_feed(rec_find_t *f, const char *buf, size_t n);   // true = nalezeno

// Nadpis ze zacatku prepisu na jednom radku; co se nevejde do cap, konci "...".
// Vraci delku, 0 = prazdny prepis.
size_t rec_title(const char *buf, size_t n, char *out, size_t cap);

// Delka bez rozseknuteho UTF-8 znaku na konci. Pro n > 0 vzdy > 0.
size_t rec_cut(const char *buf, size_t n);

// "23.12.2026 00:22" v ceskem case (vcetne letniho), "" pro 0. Zarizeni jinak
// pocita vsude v UTC a casy souboru na karte jsou take v UTC.
void rec_date(time_t utc, char *out, size_t cap);

// Length of a 16 kHz mono 16 bit WAV with a 44 B header: "1:35", "1:02:05".
void rec_duration(uint32_t wav_size, char *out, size_t cap);

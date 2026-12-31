// browse_util - ciste pomocne funkce browse UI (T5b). Bez ESP-IDF zavislosti
// (host-testovatelne jako job_view/err_state).
#pragma once

#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// Konec stranky na hranici UTF-8 znaku: odrizne JEN neuplnou, jinak platnou
// vicebajtovou sekvenci na konci (max 3 B). Neplatne bajty (osamoceny
// continuation, 0xC0/0xC1, 0xF5+) NEorezava - projdou do stranky.
// Zaruka: fill-3 <= vysledek <= fill; pro fill >= 4 je vysledek > 0.
int browse_utf8_trim(const char *buf, int fill);

// How many bytes at the start of buf belong to a character that began before it
// (0-3 continuation bytes). For a page that starts at an arbitrary offset.
int browse_utf8_skip(const char *buf, int len);

// Datum polozky seznamu "MM-DD" (UTC - zarizeni nema TZ). t pred 2020-01-01
// (nesynchronizovane hodiny, FATFS default 1980, stat fail = 0) -> "--".
void browse_fmt_date(time_t t, char *out, size_t cap);

// Prvni viditelny index okna seznamu: selected je vzdy v [first, first+rows),
// minimalni posun proti prev_first, 0 <= first <= max(0, total-rows).
int browse_list_first(int total, int selected, int rows, int prev_first);

#ifdef __cplusplus
}
#endif

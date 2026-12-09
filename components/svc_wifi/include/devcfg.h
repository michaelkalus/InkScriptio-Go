// devcfg - cista prace s obsahem /sdcard/device.txt (radky "klic=hodnota"),
// bez ESP-IDF, host testovatelna. Pouziva ji web portal pro zmenu nastaveni.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Hodnota klice (posledni vyskyt, stejne jako ctecky pri bootu: klic presne na
// zacatku radku, hodnota = zbytek radku bez CR/LF). false kdyz klic chybi nebo
// se hodnota nevejde do val (cap vcetne NUL).
bool devcfg_get(const char *in, size_t in_len, const char *key, char *val, size_t cap);

// Novy obsah souboru s key=value. Nahradi hodnotu u VSECH radku "key=",
// ostatni radky (i komentare a konce radku CRLF/LF) nechá beze zmeny; kdyz klic
// chybi, prida radek na konec (doplni chybejici koncovy konec radku, pouzije
// styl koncu radku ze souboru). Vraci delku vystupu (bez NUL, out je vzdy
// ukonceny NUL), nebo -1: neplatny klic/hodnota (prazdny klic, '=' / CR / LF /
// NUL v klici, CR / LF v hodnote, NUL bajt ve vstupu) nebo se vysledek nevejde.
int devcfg_set(const char *in, size_t in_len, const char *key, const char *value,
               char *out, size_t cap);

// Heslo portalu: 8-63 B, jen tisknutelne ASCII bez mezery (0x21-0x7E).
bool devcfg_valid_pass(const char *s);
// "left" / "right"
bool devcfg_valid_orientation(const char *s);
// "on" / "off"
bool devcfg_valid_onoff(const char *s);
// Zisk mikrofonu v dB: cislice, volitelne '.' a jedna cislice, rozsah 0-42.
bool devcfg_valid_gain(const char *s);

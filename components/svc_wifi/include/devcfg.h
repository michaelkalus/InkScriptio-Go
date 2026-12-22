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

// Heslo portalu: 8-47 B (buffer hesla ve svc_wifi je 48 B), jen tisknutelne
// ASCII bez mezery (0x21-0x7E).
#define DEVCFG_PASS_MAX  47
bool devcfg_valid_pass(const char *s);
// "left" / "right"
bool devcfg_valid_orientation(const char *s);
// "on" / "off"
bool devcfg_valid_onoff(const char *s);
// Zisk mikrofonu v dB: cislice, volitelne '.' a jedna cislice, rozsah 0-42.
bool devcfg_valid_gain(const char *s);
// Tataz hodnota v desetinach dB (0-420), nebo -1 kdyz neni platna.
int devcfg_gain_tenths(const char *s);

// Nastaveni web portalu z device.txt, ctene po bajtech (cisty automat, zadna
// zavislost na fgets ani na velikosti bufferu ctecky).
// Pravidla (stejna pro prihlaseni i pro displej):
//  - radek = bajty do LF; CR na konci radku se zahodi;
//  - plati POSLEDNI radek "web_portal=" / "web_pass=" (klic presne na zacatku);
//  - web_pass je vlastni heslo, jen kdyz ma 1-47 B bez ridicich znaku; jinak
//    (prazdne, delsi, ridici znak vcetne NUL a CR uvnitr) vlastni heslo
//    NEPLATI a pouzije se heslo zarizeni;
//  - radek delsi nez DEVCFG_WEB_LINE se ignoruje CELY; zacina-li "web_pass=",
//    vlastni heslo neplati;
//  - web_portal vypina jen presna hodnota "off";
//  - komentar za hodnotou je soucast hodnoty.
#define DEVCFG_WEB_LINE 64
typedef struct {
    bool portal_off;
    bool has_pass;
    char pass[DEVCFG_PASS_MAX + 1];
    char line[DEVCFG_WEB_LINE];   // rozpracovany radek (bez LF)
    size_t len;
    bool overflow;                // radek je delsi nez line
} devcfg_web_t;
void devcfg_web_begin(devcfg_web_t *w);
void devcfg_web_feed(devcfg_web_t *w, const char *data, size_t n);
// Konec souboru: vyhodnoti posledni radek bez LF.
void devcfg_web_end(devcfg_web_t *w);

// Ctecky device.txt pri bootu ctou po radcich do 64 B bufferu: delsi radek se
// rozpadne na kusy a pokracovani muze vypadat jako klic. Web proto upravuje jen
// soubor, kteremu rozumi stejne jako ctecky: bez NUL, bez BOM, radky <= 60 B,
// zadny CR mimo konec radku CRLF.
#define DEVCFG_LINE_MAX  60
bool devcfg_editable(const char *in, size_t in_len);

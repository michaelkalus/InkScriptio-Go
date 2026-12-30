// store_inf - format souboru .inf (trvaly stav jedne nahravky). Jen prace
// s textem v pameti, ciste C bez ESP-IDF (host-testovatelne).
//
//   v=1
//   klic=hodnota
//
// ASCII, klic [a-z0-9_]{1,16}, nejvys STORE_INF_MAX bajtu. Klice, ktere tato
// verze nezna, se pri zmene zachovaji (budouci typ nahravky, odskrtnuti ukolu).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STORE_INF_MAX      1024
#define STORE_INF_KEY_MAX  16

typedef enum {
    STORE_INF_OK = 0,
    STORE_INF_MISSING,   // soubor neni (tady se nevraci, urcuje svc_store)
    STORE_INF_BAD,       // precteny, ale poskozeny / neznama verze
    STORE_INF_IO_ERROR,  // nejde precist (nevime, co v nem je; tady se nevraci)
} store_inf_status_t;

// OK = jen tisknutelne ASCII a konce radku (\n nebo \r\n), kazdy neprazdny
// radek je klic=hodnota a prave jednou je v=1. Jinak BAD.
store_inf_status_t store_inf_check(const char *buf, size_t len);

// Hodnota klice (pri duplicite plati posledni). false = klic neni, nebo se
// hodnota nevejde do cap (vcetne NUL).
bool store_inf_get(const char *buf, size_t len, const char *key, char *out, size_t cap);

// Is the key there at all? Tells a missing key from a value that does not fit.
bool store_inf_has(const char *buf, size_t len, const char *key);

// Nastavi klic na miste (value NULL = odebere), ostatni radky a poradi zachova.
// Prazdny obsah (len 0) nejdriv dostane "v=1". Vraci novou delku a ukonci NUL;
// -1 = neplatny klic/hodnota, klic "v", poskozeny obsah nebo se nevejde do
// cap/STORE_INF_MAX - buf pak zustane beze zmeny. Bere ~1 kB zasobniku.
int store_inf_set(char *buf, size_t len, size_t cap, const char *key, const char *value);

#ifdef __cplusplus
}
#endif

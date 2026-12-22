// devpass - heslo zarizeni (cista logika bez ESP-IDF, host test).
// Kazdy kus ma vlastni nahodne heslo: plati pro sit nastaveni (SoftAP) i pro
// prihlaseni do portalu, dokud si uzivatel nenastavi vlastni.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define DEVPASS_LEN 8

// Zdroj nahody: naplni n bajtu. Vraci false pri selhani.
typedef bool (*devpass_rnd_t)(void *buf, size_t n, void *ctx);

// Vygeneruje DEVPASS_LEN znaku z abecedy bez zamennych znaku (bez i, l, o, 0,
// 1; 31 symbolu). Znaky jsou rovnomerne (bajty mimo nasobek 31 se zahazuji).
// out musi mit DEVPASS_LEN + 1. Vraci false, kdyz zdroj selze nebo nedodava
// pouzitelne bajty (out je pak prazdny retezec).
bool devpass_generate(devpass_rnd_t rnd, void *ctx, char *out);

// Presne DEVPASS_LEN znaku z abecedy.
bool devpass_valid(const char *s);

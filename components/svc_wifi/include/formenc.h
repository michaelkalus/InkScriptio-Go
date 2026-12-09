// formenc - prisny parser tela application/x-www-form-urlencoded (cisty, host test).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define FORM_MISSING  (-1)   // pole v tele neni
#define FORM_BAD      (-2)   // duplicitni pole, vadna %xx sekvence, dekodovany
                             // NUL/CR/LF, nebo se hodnota nevejde do out

// Najde pole presne daneho jmena (rozlisuje velikost pismen), dekoduje hodnotu
// jednou ('+' = mezera, %xx) do out (cap vcetne NUL). Vraci delku hodnoty (>= 0),
// FORM_MISSING nebo FORM_BAD. Pri chybe je out prazdny retezec.
int form_field(const char *body, size_t len, const char *name, char *out, size_t cap);

// Cele telo je dobre utvorene: jmena poli jen [A-Za-z0-9_] (zadne zakodovane
// jmeno, ktere by obeslo presnou shodu), zadny prazdny par, vsechny %xx platne.
// Volat pred form_field - pak plati, ze nic v tele nebylo tise preskoceno.
bool form_valid(const char *body, size_t len);

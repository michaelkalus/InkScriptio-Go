// Host test prisneho parseru formulare (formenc).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "formenc.h"

static char v[32];

static int get(const char *body, const char *name)
{
    return form_field(body, strlen(body), name, v, sizeof(v));
}

int main(void)
{
    assert(get("a=1&b=two", "a") == 1 && strcmp(v, "1") == 0);
    assert(get("a=1&b=two", "b") == 3 && strcmp(v, "two") == 0);
    assert(get("a=1&b=two", "c") == FORM_MISSING && v[0] == '\0');
    assert(get("", "a") == FORM_MISSING);
    assert(get("a=", "a") == 0 && v[0] == '\0');
    assert(get("a&b=1", "a") == 0);
    // jmeno presne: prefix / pripona / velikost pismen se nepocita
    assert(get("pass2=x&xpass=y&PASS=z", "pass") == FORM_MISSING);
    // dekodovani jednou: + = mezera, %2B = plus, %26 %3D %23 %25 doslova
    assert(get("p=a+b%2Bc%26d%3De%23f%25g", "p") == 13 && strcmp(v, "a b+c&d=e#f%g") == 0);
    assert(get("p=%2541", "p") == 3 && strcmp(v, "%41") == 0);
    // '=' v hodnote
    assert(get("p=a=b", "p") == 3 && strcmp(v, "a=b") == 0);
    // chyby
    assert(get("a=1&a=2", "a") == FORM_BAD && v[0] == '\0');
    assert(get("a=1&a", "a") == FORM_BAD);
    assert(get("a=%", "a") == FORM_BAD);
    assert(get("a=%4", "a") == FORM_BAD);
    assert(get("a=%zz", "a") == FORM_BAD);
    assert(get("a=x%00y", "a") == FORM_BAD);
    assert(get("a=x%0Ay", "a") == FORM_BAD);
    assert(get("a=x%0dy", "a") == FORM_BAD);
    assert(form_field("a=x\ny", 5, "a", v, sizeof(v)) == FORM_BAD);
    // hranice bufferu: 31 znaku se vejde, 32 ne
    char body[64] = "a=";
    memset(body + 2, 'x', 31); body[33] = '\0';
    assert(get(body, "a") == 31);
    body[33] = 'x'; body[34] = '\0';
    assert(get(body, "a") == FORM_BAD && v[0] == '\0');
    // delka tela se respektuje (bez NUL za koncem)
    assert(form_field("a=1&b=2", 3, "b", v, sizeof(v)) == FORM_MISSING);
    assert(form_field("a=12", 3, "a", v, sizeof(v)) == 1 && strcmp(v, "1") == 0);
    assert(form_field("a=1", 3, "a", v, 0) == FORM_BAD);
    // form_valid
    assert(form_valid("", 0) && form_valid("a=1&b_2=x%20y&c", 15));
    assert(!form_valid("mic%5Fgain=20", 13));     // zakodovane jmeno
    assert(!form_valid("a=1&&b=2", 8) && !form_valid("=1", 2) && form_valid("a=1&", 4));
    assert(!form_valid("a=%zz", 5) && !form_valid("a=%4", 4) && !form_valid("a b=1", 5));
    assert(!form_valid("x=1&y=%", 7));
    printf("test_formenc OK\n");
    return 0;
}

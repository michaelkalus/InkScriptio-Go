// Host test hlidani SD karty.
#include <stdio.h>
#include "card_watch.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define A CARD_SAMPLE_ALIVE
#define P CARD_SAMPLE_PRESENT
#define X CARD_SAMPLE_ABSENT

int main(void)
{
    card_watch_t w;
    // Vytazeni za chodu a vraceni.
    card_watch_init(&w, true);
    CHECK(!card_watch_step(&w, A) && w.state == CARD_OK);
    CHECK(!card_watch_step(&w, X) && !card_watch_step(&w, X) && w.state == CARD_OK);
    CHECK(!card_watch_step(&w, X) && w.state == CARD_MISSING);
    CHECK(!card_watch_step(&w, P) && w.state == CARD_MISSING);
    CHECK(card_watch_step(&w, P));
    CHECK(card_watch_step(&w, P));                       // restart odmitnut -> zkusi se znovu

    // Kratky vypadek dotazu nic neznamena a nescita se.
    card_watch_init(&w, true);
    for (int i = 0; i < 10; i++) {
        CHECK(!card_watch_step(&w, X) && !card_watch_step(&w, X) && !card_watch_step(&w, A));
        CHECK(w.state == CARD_OK);
    }
    // Vracena karta se muze ohlasit jako puvodni (dostala stejnou adresu pri
    // nedokoncenem osloveni; zkouska na desce 2026-12-22) -> restart i tak.
    card_watch_step(&w, X); card_watch_step(&w, X); card_watch_step(&w, X);
    CHECK(w.state == CARD_MISSING);
    CHECK(!card_watch_step(&w, A) && w.state == CARD_MISSING);
    CHECK(card_watch_step(&w, A) && w.state == CARD_MISSING);

    // Karta skrta v kontaktech.
    card_watch_init(&w, false);
    CHECK(!card_watch_step(&w, X) && w.state == CARD_MISSING);
    CHECK(!card_watch_step(&w, P) && !card_watch_step(&w, X) && !card_watch_step(&w, P));
    CHECK(card_watch_step(&w, P));

    // Necitelna karta od startu: zadna smycka restartu; po vymene uz ano.
    card_watch_init(&w, false);
    for (int i = 0; i < 20; i++) CHECK(!card_watch_step(&w, P) && w.state == CARD_UNREADABLE);
    CHECK(!card_watch_step(&w, X) && w.state == CARD_MISSING);
    CHECK(!card_watch_step(&w, P) && card_watch_step(&w, P));

    printf(fails ? "card_watch: %d FAIL\n" : "card_watch: OK\n", fails);
    return fails ? 1 : 0;
}

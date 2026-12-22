#include "card_watch.h"

void card_watch_init(card_watch_t *w, bool mounted)
{
    w->state = mounted ? CARD_OK : CARD_MISSING;
    w->gone = false;
    w->absent = 0;
    w->present = 0;
}

bool card_watch_step(card_watch_t *w, card_sample_t s)
{
    if (s == CARD_SAMPLE_ALIVE && w->state == CARD_OK) {
        w->absent = 0;
        return false;
    }
    if (s == CARD_SAMPLE_ABSENT) {
        w->present = 0;
        if (w->state == CARD_OK && ++w->absent < CARD_WATCH_LOST_SAMPLES) {
            return false;
        }
        w->state = CARD_MISSING;
        w->gone = true;
        return false;
    }
    // PRESENT, nebo ALIVE po ztrate: vracena karta muze odpovidat na adresu te
    // puvodni, ale pripojeni uz neplati -> taky restart.
    if (!w->gone) {
        w->state = CARD_UNREADABLE;
        return false;
    }
    return ++w->present >= CARD_WATCH_RETURN_SAMPLES;
}

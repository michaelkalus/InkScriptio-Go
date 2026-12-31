// browse_hold - cista logika sleep-hold generaci (viz browse_hold.h).
#include "browse_hold.h"

uint32_t browse_hold_begin(browse_hold_t *h)
{
    h->hold = true;
    h->sleep_gen++;
    return h->sleep_gen;
}

void browse_hold_end(browse_hold_t *h)
{
    h->hold = false;
}

bool browse_hold_poll(browse_hold_t *h, bool *need_ack)
{
    *need_ack = false;
    if (!h->hold) {
        return false;
    }
    if (h->ack_gen != h->sleep_gen) {
        h->ack_gen = h->sleep_gen;
        *need_ack = true;
    }
    return true;
}

bool browse_hold_acked(const browse_hold_t *h, uint32_t gen)
{
    return h->ack_gen == gen;
}

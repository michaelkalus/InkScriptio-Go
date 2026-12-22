#include "batt_guard.h"

bool batt_guard_sample(batt_guard_t *g, bool recording, uint32_t gen, int mv, bool charging)
{
    if (!recording || g->gen != gen) {
        g->low = 0;
        g->gen = gen;
    }
    if (!recording) {
        return false;
    }
    if (mv < BATT_GUARD_VALID_MV) {
        return false;           // nevime nic -> pocet nechat byt
    }
    if (charging || mv >= BATT_GUARD_LOW_MV) {
        g->low = 0;
        return false;
    }
    return ++g->low >= BATT_GUARD_SAMPLES;
}

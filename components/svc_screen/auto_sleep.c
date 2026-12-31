#include "auto_sleep.h"

bool auto_sleep_step(auto_sleep_t *s, const auto_sleep_in_t *in)
{
    if (in->charging) {
        s->charge_us = in->now_us;
        s->clear_us = in->now_us;
        return false;
    }
    int64_t last = in->activity_us > s->charge_us ? in->activity_us : s->charge_us;
    int64_t idle = in->now_us - last;
    bool wait = in->waiting && !in->low_batt && idle < AUTO_SLEEP_WAIT_MAX_US;
    if (in->busy || wait) {
        s->clear_us = in->now_us;
        return false;
    }
    int64_t limit = in->timeout_us;
    if (in->low_batt && (limit <= 0 || limit > AUTO_SLEEP_LOW_BATT_US)) {
        limit = AUTO_SLEEP_LOW_BATT_US;
    }
    if (limit <= 0 || idle < limit || in->now_us - s->clear_us < AUTO_SLEEP_CLEAR_US) {
        return false;
    }
    s->clear_us = in->now_us;
    return true;
}

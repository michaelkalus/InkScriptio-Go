#include "rec_screen.h"

void rec_screen_start(rec_screen_t *s, int64_t now_us)
{
    s->recording = true;
    s->off = false;
    s->last_us = now_us;
}

void rec_screen_stop(rec_screen_t *s)
{
    s->recording = false;
    s->off = false;
}

bool rec_screen_button(rec_screen_t *s, int64_t now_us, bool is_stop)
{
    bool was_off = s->off;
    s->off = false;
    s->last_us = now_us;
    return was_off && !is_stop;
}

void rec_screen_wake(rec_screen_t *s, int64_t now_us)
{
    if (s->recording) {
        s->off = false;
        s->last_us = now_us;
    }
}

bool rec_screen_tick(rec_screen_t *s, int64_t now_us)
{
    if (!s->recording || s->off || now_us - s->last_us < REC_SCREEN_TIMEOUT_US) {
        return false;
    }
    s->off = true;
    return true;
}

#include "rec_screen.h"

void rec_screen_init(rec_screen_t *s, int64_t now_us, int64_t rec_us, int64_t idle_us)
{
    *s = (rec_screen_t){ .rec_us = rec_us, .idle_us = idle_us, .last_us = now_us };
}

void rec_screen_start(rec_screen_t *s, int64_t now_us)
{
    s->recording = true;
    rec_screen_wake(s, now_us);
}

void rec_screen_stop(rec_screen_t *s, int64_t now_us)
{
    s->recording = false;
    rec_screen_wake(s, now_us);
}

bool rec_screen_button(rec_screen_t *s, int64_t now_us, bool is_rec)
{
    bool was_off = s->off;
    rec_screen_wake(s, now_us);
    return was_off && !is_rec;
}

void rec_screen_wake(rec_screen_t *s, int64_t now_us)
{
    s->off = false;
    s->last_us = now_us;
}

rec_screen_act_t rec_screen_tick(rec_screen_t *s, int64_t now_us, bool hold)
{
    if (hold && !s->recording) {
        bool was_off = s->off;
        rec_screen_wake(s, now_us);
        return was_off ? REC_SCREEN_ON : REC_SCREEN_KEEP;
    }
    int64_t limit = s->recording ? s->rec_us : s->idle_us;
    if (s->off || limit <= 0 || now_us - s->last_us < limit) {
        return REC_SCREEN_KEEP;
    }
    s->off = true;
    return REC_SCREEN_OFF;
}

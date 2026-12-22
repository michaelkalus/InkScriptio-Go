#include "batlog_core.h"

#include <stdio.h>
#include <string.h>

void batlog_begin(batlog_t *b, const char *path, int64_t now_us)
{
    const char *slash = strrchr(path, '/');
    b->active = true;
    b->started = false;
    b->start_us = now_us;
    b->next_us = now_us + BATLOG_PERIOD_US;
    snprintf(b->name, sizeof(b->name), "%s", slash != NULL ? slash + 1 : path);
}

const char *batlog_due(batlog_t *b, int64_t now_us)
{
    if (!b->active) {
        return NULL;
    }
    if (!b->started) {
        b->started = true;
        return "start";
    }
    if (now_us < b->next_us) {
        return NULL;
    }
    // Nejblizsi dalsi nasobek periody (vynechane radky se nedohaneji).
    b->next_us += ((now_us - b->next_us) / BATLOG_PERIOD_US + 1) * BATLOG_PERIOD_US;
    return "run";
}

bool batlog_format(const batlog_t *b, char *out, size_t len, const char *time,
                   const char *event, int64_t now_us, int mv, bool charging, bool screen_off)
{
    int n = snprintf(out, len, "%s,%s,%s,%ld,%d,%d,%d\n", time, b->name, event,
                     (long)((now_us - b->start_us) / 1000000), mv, charging ? 1 : 0,
                     screen_off ? 0 : 1);
    return n > 0 && (size_t)n < len;
}

#include "dev_limits.h"
#include "devcfg.h"
#include "i18n.h"

const limit_desc_t dev_limits[LIMIT_COUNT] = {
    [LIMIT_REC_GAIN] = {
        .key = "rec_gain_db", .label = N_("Recording boost (dB)"),
        .hint = N_("1 to 24, 0 = off. Helps with quiet speech. A higher value makes both speech and "
                   "background noise louder. Applies to new recordings."),
        .error = N_("The recording boost must be 1 to 24 dB, or 0."),
        .def = 15, .min = 1, .max = 24, .zero_off = true },
    [LIMIT_REC_MAX] = {
        .key = "rec_max_min", .label = N_("Longest recording (min)"),
        .hint = N_("10 to 240. Then the recording is saved and ends. An hour of audio takes about 110 MB, "
                   "InkScriptio accepts 200 MB by default (about 109 minutes)."),
        .error = N_("The longest recording must be 10 to 240 minutes."),
        .def = 120, .min = 10, .max = 240, .zero_off = false },
    [LIMIT_REC_SCREEN] = {
        .key = "rec_screen_s", .label = N_("Turn the display off while recording (s)"),
        .hint = N_("5 to 600, 0 = never. Recording continues."),
        .error = N_("The time to turn the display off while recording must be 5 to 600 s, or 0."),
        .def = 15, .min = 5, .max = 600, .zero_off = true },
    [LIMIT_IDLE_SCREEN] = {
        .key = "idle_screen_s", .label = N_("Turn the display off when idle (s)"),
        .hint = N_("10 to 3600, 0 = never. The first press only turns the display on."),
        .error = N_("The time to turn the display off when idle must be 10 to 3600 s, or 0."),
        .def = 60, .min = 10, .max = 3600, .zero_off = true },
    [LIMIT_SLEEP] = {
        .key = "sleep_min", .label = N_("Sleep when idle (min)"),
        .hint = N_("1 to 240, 0 = never. It does not sleep while recording, uploading or charging. "
                   "The PWR button wakes it."),
        .error = N_("The time to sleep must be 1 to 240 minutes, or 0."),
        .def = 10, .min = 1, .max = 240, .zero_off = true },
};

int dev_limit_parse(limit_id_t id, const char *s)
{
    if (s == NULL || id < 0 || id >= LIMIT_COUNT) {
        return -1;
    }
    int v = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 5) {
        v = v * 10 + (s[i++] - '0');
    }
    if (i == 0) {
        return -1;
    }
    while (s[i] == ' ' || s[i] == '\t') {
        i++;
    }
    if (s[i] != '\0' && s[i] != '#') {
        return -1;
    }
    const limit_desc_t *d = &dev_limits[id];
    if (v == 0 && d->zero_off) {
        return 0;
    }
    return (v >= d->min && v <= d->max) ? v : -1;
}

int dev_limit_get(limit_id_t id, const char *cfg, size_t len)
{
    char v[DEVCFG_LINE_MAX + 4];
    int n = devcfg_get(cfg, len, dev_limits[id].key, v, sizeof(v)) ? dev_limit_parse(id, v) : -1;
    return n >= 0 ? n : dev_limits[id].def;
}

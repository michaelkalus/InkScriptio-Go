#include "dev_limits.h"
#include "devcfg.h"

const limit_desc_t dev_limits[LIMIT_COUNT] = {
    [LIMIT_REC_GAIN] = {
        .key = "rec_gain_db", .label = "Zesileni nahravky (dB)",
        .hint = "1 az 24, 0 = vypnuto. Pomaha u tiche reci. Vyssi = "
                "hlasitejsi rec i sum v pozadi. Plati pro nove nahravky.",
        .error = "Zesileni nahravky musi byt 1 az 24 dB, nebo 0.",
        .def = 15, .min = 1, .max = 24, .zero_off = true },
    [LIMIT_REC_MAX] = {
        .key = "rec_max_min", .label = "Nejdelsi nahravka (min)",
        .hint = "10 az 240. Pak se nahravka ulozi a skonci. Hodina zvuku ma asi 110 MB, "
                "InkScriptio ve vychozim nastaveni prijme 200 MB (asi 109 minut).",
        .error = "Nejdelsi nahravka musi byt 10 az 240 minut.",
        .def = 120, .min = 10, .max = 240, .zero_off = false },
    [LIMIT_REC_SCREEN] = {
        .key = "rec_screen_s", .label = "Zhasnout displej pri nahravani (s)",
        .hint = "5 az 600, 0 = nezhasinat. Nahravani bezi dal.",
        .error = "Zhasnuti displeje pri nahravani musi byt 5 az 600 s, nebo 0.",
        .def = 15, .min = 5, .max = 600, .zero_off = true },
    [LIMIT_IDLE_SCREEN] = {
        .key = "idle_screen_s", .label = "Zhasnout displej pri necinnosti (s)",
        .hint = "10 az 3600, 0 = nezhasinat. Prvni stisk displej jen rozsviti.",
        .error = "Zhasnuti displeje pri necinnosti musi byt 10 az 3600 s, nebo 0.",
        .def = 60, .min = 10, .max = 3600, .zero_off = true },
    [LIMIT_SLEEP] = {
        .key = "sleep_min", .label = "Uspat pri necinnosti (min)",
        .hint = "1 az 240, 0 = vypnuto. Neuspi se pri nahravani, odesilani ani nabijeni. "
                "Probudi ho tlacitko PWR.",
        .error = "Uspani musi byt 1 az 240 minut, nebo 0.",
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

// Host test nastavitelnych limitu z device.txt.
#include <stdio.h>
#include <string.h>
#include "dev_limits.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static int get(limit_id_t id, const char *cfg) { return dev_limit_get(id, cfg, strlen(cfg)); }

int main(void)
{
    // vychozi hodnoty (i pro prazdny soubor a chybejici klic)
    CHECK(dev_limit_get(LIMIT_REC_MAX, NULL, 0) == 120);
    CHECK(get(LIMIT_REC_SCREEN, "") == 15);
    CHECK(get(LIMIT_IDLE_SCREEN, "orientation=left\n") == 60);
    CHECK(get(LIMIT_SLEEP, "") == 10);
    CHECK(get(LIMIT_REC_GAIN, "") == 15);
    CHECK(get(LIMIT_REC_GAIN, "rec_gain_db=0\n") == 0 && get(LIMIT_REC_GAIN, "rec_gain_db=25\n") == 15);

    // hodnoty ze souboru, CRLF, komentar, posledni vyskyt
    const char *cfg = "rec_max_min=240\r\nrec_screen_s=0\r\nidle_screen_s=30   # pozn\r\nsleep_min=5\r\nsleep_min=7";
    CHECK(get(LIMIT_REC_MAX, cfg) == 240 && get(LIMIT_REC_SCREEN, cfg) == 0);
    CHECK(get(LIMIT_IDLE_SCREEN, cfg) == 30 && get(LIMIT_SLEEP, cfg) == 7);

    // neplatna hodnota = vychozi
    CHECK(get(LIMIT_REC_MAX, "rec_max_min=0\n") == 120);
    CHECK(get(LIMIT_REC_MAX, "rec_max_min=241\n") == 120);
    CHECK(get(LIMIT_SLEEP, "sleep_min=abc\n") == 10);

    // hranice
    for (int i = 0; i < LIMIT_COUNT; i++) {
        const limit_desc_t *d = &dev_limits[i];
        char s[16];
        snprintf(s, sizeof(s), "%d", d->min);     CHECK(dev_limit_parse(i, s) == d->min);
        snprintf(s, sizeof(s), "%d", d->max);     CHECK(dev_limit_parse(i, s) == d->max);
        snprintf(s, sizeof(s), "%d", d->max + 1); CHECK(dev_limit_parse(i, s) == -1);
        if (d->min > 1) { snprintf(s, sizeof(s), "%d", d->min - 1); CHECK(dev_limit_parse(i, s) == -1); }
        CHECK(dev_limit_parse(i, "0") == (d->zero_off ? 0 : -1));
        CHECK(d->def >= d->min && d->def <= d->max);
    }
    CHECK(dev_limit_parse(LIMIT_SLEEP, "") == -1 && dev_limit_parse(LIMIT_SLEEP, NULL) == -1);
    CHECK(dev_limit_parse(LIMIT_SLEEP, "-5") == -1 && dev_limit_parse(LIMIT_SLEEP, "5.5") == -1);
    CHECK(dev_limit_parse(LIMIT_SLEEP, "5 min") == -1 && dev_limit_parse(LIMIT_SLEEP, " 5") == -1);
    CHECK(dev_limit_parse(LIMIT_SLEEP, "99999999999") == -1);

    printf(fails ? "dev_limits: %d FAIL\n" : "dev_limits: OK\n", fails);
    return fails ? 1 : 0;
}

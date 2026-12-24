#include "batt_pct.h"

static const struct { int mv, pct; } CURVE[] = {
    { 3390,   0 }, { 3438,   5 }, { 3480,  10 }, { 3537,  20 },
    { 3594,  30 }, { 3648,  40 }, { 3726,  50 }, { 3813,  60 },
    { 3882,  70 }, { 3948,  80 }, { 4008,  90 }, { 4100, 100 },
};
#define N ((int)(sizeof(CURVE) / sizeof(CURVE[0])))

int batt_pct_curve(int mv)
{
    if (mv <= CURVE[0].mv) { return 0; }
    for (int i = 1; i < N; i++) {
        if (mv < CURVE[i].mv) {
            int dv = CURVE[i].mv - CURVE[i - 1].mv;
            int dp = CURVE[i].pct - CURVE[i - 1].pct;
            return CURVE[i - 1].pct + ((mv - CURVE[i - 1].mv) * dp + dv / 2) / dv;
        }
    }
    return 100;
}

int batt_pct_step(batt_pct_t *b, int mv, bool charging)
{
    if (mv < BATT_PCT_VALID_MV) {
        b->avg_mv = 0.0f;       // po obnoveni mereni zacit znovu
        return 0;
    }
    bool first = (b->avg_mv == 0.0f);
    bool fresh = first || (charging != b->charging);
    b->charging = charging;
    b->avg_mv = fresh ? (float)mv : b->avg_mv + ((float)mv - b->avg_mv) / BATT_PCT_AVG;

    int pct = batt_pct_curve((int)(b->avg_mv + 0.5f) - (charging ? BATT_PCT_CHARGE_MV : 0));
    if (pct < 1) { pct = 1; }
    if (charging && pct > 99) { pct = 99; }

    bool take = charging ? (first || pct > b->shown)
                         : (fresh || pct < b->shown || pct >= b->shown + BATT_PCT_BACK);
    if (take) {
        b->shown = pct;
    }
    return b->shown;
}

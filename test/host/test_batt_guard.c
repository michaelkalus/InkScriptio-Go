// Host test ukonceni nahravky pri vybite baterii.
#include <stdio.h>
#include "batt_guard.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static bool feed(batt_guard_t *g, int n, uint32_t gen, int mv, bool chg)
{
    bool r = false;
    for (int i = 0; i < n; i++) r = batt_guard_sample(g, true, gen, mv, chg);
    return r;
}

int main(void)
{
    batt_guard_t g = { 0 };
    CHECK(!feed(&g, 14, 1, 3399, false));
    CHECK(feed(&g, 1, 1, 3399, false));

    g = (batt_guard_t){ 0 };                             // kratky propad nevadi
    CHECK(!feed(&g, 14, 1, 3300, false) && !feed(&g, 1, 1, 3400, false));
    CHECK(!feed(&g, 14, 1, 3300, false));
    CHECK(!feed(&g, 1, 2, 3300, false));                 // nova nahravka pocita znovu
    CHECK(!batt_guard_sample(&g, false, 2, 3300, false) && g.low == 0);

    CHECK(!feed(&g, 100, 3, 3300, true));                // nabiji se
    CHECK(!feed(&g, 100, 3, 0, false));                  // chyba mereni
    CHECK(!feed(&g, 100, 3, 2499, false));               // bez baterie
    CHECK(!feed(&g, 14, 3, 3300, false) && !feed(&g, 5, 3, 0, false) && feed(&g, 1, 3, 3300, false));
    printf(fails ? "batt_guard: %d FAIL\n" : "batt_guard: OK\n", fails);
    return fails ? 1 : 0;
}

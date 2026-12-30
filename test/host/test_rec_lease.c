// Host test: rec_lease (rezervace nahravky pro cteni a mazani).
#include <stdio.h>
#include "rec_lease.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

int main(void)
{
    const store_id_t a = { STORE_KIND_REC, 1 };
    const store_id_t b = { STORE_KIND_TASK, 1 };   // stejne cislo, jiny druh
    rec_lease_t t = { 0 };

    // mazani ceka na ctenare a nove uz nepusti
    CHECK(rec_lease_share(&t, a) && rec_lease_share(&t, a));
    CHECK(rec_lease_claim(&t, a) && !rec_lease_claim_ready(&t, a));
    CHECK(!rec_lease_share(&t, a) && !rec_lease_claim(&t, a) && rec_lease_share(&t, b));
    rec_lease_unshare(&t, a);
    CHECK(!rec_lease_claim_ready(&t, a));
    rec_lease_unshare(&t, a);
    CHECK(rec_lease_claim_ready(&t, a));
    rec_lease_unclaim(&t, a);
    CHECK(rec_lease_share(&t, a));

    // zruseny narok (timeout) necha ctenare byt
    CHECK(rec_lease_claim(&t, a));
    rec_lease_unclaim(&t, a);
    CHECK(rec_lease_share(&t, a));
    rec_lease_unshare(&t, a);
    CHECK(rec_lease_claim(&t, a) && !rec_lease_claim_ready(&t, a));
    rec_lease_unclaim(&t, a);
    rec_lease_unshare(&t, a);
    rec_lease_unshare(&t, b);

    // uvolneni bez rezervace nic nezmeni
    rec_lease_unshare(&t, a);
    rec_lease_unclaim(&t, b);
    CHECK(!rec_lease_claim_ready(&t, a));          // bez naroku neni co byt pripravene
    CHECK(rec_lease_claim(&t, a) && rec_lease_claim_ready(&t, a));
    rec_lease_unclaim(&t, a);

    // a reader learns that a delete waits for the same recording
    CHECK(!rec_lease_wanted(&t, a));
    CHECK(rec_lease_share(&t, a) && !rec_lease_wanted(&t, a));
    CHECK(rec_lease_claim(&t, b) && !rec_lease_wanted(&t, a) && rec_lease_wanted(&t, b));
    rec_lease_unclaim(&t, b);
    CHECK(rec_lease_claim(&t, a) && rec_lease_wanted(&t, a));
    rec_lease_unclaim(&t, a);
    CHECK(!rec_lease_wanted(&t, a));
    rec_lease_unshare(&t, a);

    // plna tabulka
    for (int i = 0; i < REC_LEASE_SLOTS; i++) {
        CHECK(rec_lease_share(&t, (store_id_t){ STORE_KIND_REC, 100 + i }));
    }
    CHECK(!rec_lease_share(&t, a) && !rec_lease_claim(&t, a));
    CHECK(rec_lease_share(&t, (store_id_t){ STORE_KIND_REC, 100 }));   // uz drzena projde
    rec_lease_unshare(&t, (store_id_t){ STORE_KIND_REC, 101 });
    CHECK(rec_lease_claim(&t, a));

    printf(s_fail ? "test_rec_lease: %d FAIL\n" : "test_rec_lease OK\n", s_fail);
    return s_fail != 0;
}

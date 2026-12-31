// Host test logiky sleep-hold generaci (browse_hold).
#include <stdio.h>
#include "browse_hold.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void test_basic(void)
{
    browse_hold_t h = { 0 };
    bool need = true;
    CHECK(!browse_hold_poll(&h, &need) && !need);        // bez holdu nic
    uint32_t g1 = browse_hold_begin(&h);
    CHECK(!browse_hold_acked(&h, g1));
    CHECK(browse_hold_poll(&h, &need) && need);          // prvni poll -> ACK
    CHECK(browse_hold_acked(&h, g1));
    CHECK(browse_hold_poll(&h, &need) && !need);         // dalsi probuzeni: uz potvrzeno
    browse_hold_end(&h);
    CHECK(!browse_hold_poll(&h, &need) && !need);
}

// gen1 vyprsi (task nestihl poll), resume, hned gen2 pred odparkovanim
static void test_gen1_timeout_then_gen2(void)
{
    browse_hold_t h = { 0 };
    bool need;
    uint32_t g1 = browse_hold_begin(&h);
    CHECK(!browse_hold_acked(&h, g1));                   // prepare gen1 timeout
    browse_hold_end(&h);                                 // resume
    uint32_t g2 = browse_hold_begin(&h);                 // B-long znovu
    CHECK(g2 != g1);
    CHECK(browse_hold_poll(&h, &need) && need);          // task musi ACKnout gen2
    CHECK(browse_hold_acked(&h, g2) && !browse_hold_acked(&h, g1));
}

// Task zaparkovany s ACK gen1; sleep selze (resume) a pred probuzenim tasku
// zacne gen2 -> bity RESUME|SLEEP se sloucily, hold stale true: poll musi ACKnout gen2.
static void test_parked_across_generations(void)
{
    browse_hold_t h = { 0 };
    bool need;
    uint32_t g1 = browse_hold_begin(&h);
    CHECK(browse_hold_poll(&h, &need) && need && browse_hold_acked(&h, g1));
    browse_hold_end(&h);
    uint32_t g2 = browse_hold_begin(&h);
    CHECK(browse_hold_poll(&h, &need) && need);          // BLOCKER kolo 4: novy ACK
    CHECK(browse_hold_acked(&h, g2));
    CHECK(browse_hold_poll(&h, &need) && !need);         // zadny dvojity ACK
}

// Stary ACK (gen1) nesmi projit jako ACK gen2
static void test_stale_ack(void)
{
    browse_hold_t h = { 0 };
    bool need;
    uint32_t g1 = browse_hold_begin(&h);
    browse_hold_poll(&h, &need);
    browse_hold_end(&h);
    uint32_t g2 = browse_hold_begin(&h);
    CHECK(browse_hold_acked(&h, g1) && !browse_hold_acked(&h, g2)); // prepare gen2 ceka dal
}

int main(void)
{
    test_basic();
    test_gen1_timeout_then_gen2();
    test_parked_across_generations();
    test_stale_ack();
    if (fails) {
        printf("test_browse_hold: %d FAIL\n", fails);
        return 1;
    }
    printf("test_browse_hold: OK\n");
    return 0;
}

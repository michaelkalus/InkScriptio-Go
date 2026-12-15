#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "job_sched.h"

#define CAP 20

static void test_parse(void)
{
    char id[128];
    int att;

    // validni oba klice
    assert(job_state_parse("job=abc123\nattempts=3\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(strcmp(id, "abc123") == 0 && att == 3);

    // prazdny job (upload retry stav)
    assert(job_state_parse("job=\nattempts=5\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(id[0] == '\0' && att == 5);

    // jen attempts (chybi job) - je to platny stav
    assert(job_state_parse("attempts=2\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(id[0] == '\0' && att == 2);

    // duplicitni klic -> posledni vyhrava
    assert(job_state_parse("job=aaa\njob=bbb\nattempts=1\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(strcmp(id, "bbb") == 0 && att == 1);

    // clamp attempts nad cap
    assert(job_state_parse("job=x\nattempts=999\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == CAP);

    // zaporne / necislo / castecne cislo -> 0
    assert(job_state_parse("job=x\nattempts=-4\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);
    assert(job_state_parse("job=x\nattempts=abc\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);
    assert(job_state_parse("job=x\nattempts=12abc\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);   // castecne numericke -> 0 (nesmi projit jako 12)

    // pretekajici cislo -> clamp na cap
    assert(job_state_parse("job=x\nattempts=99999999999\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == CAP);
    assert(job_state_parse("job=x\nattempts=999999999999999999999999\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);   // prilis dlouha hodnota (nevejde se do tmp[16]) -> malformed

    // prilis dlouha hodnota s garbagem (16 cislic + x) -> malformed
    assert(job_state_parse("job=x\nattempts=1111111111111111x\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);

    // prazdna hodnota attempts= -> malformed
    assert(job_state_parse("job=x\nattempts=\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(att == 0);

    // CRLF a neznamy radek
    assert(job_state_parse("job=y\r\nfoo=bar\r\nattempts=7\r\n", id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(strcmp(id, "y") == 0 && att == 7);

    // prilis dlouhy job_id -> truncate = malformed (false, prazdny id)
    char small[4];
    assert(job_state_parse("job=toolong\nattempts=1\n", small, sizeof(small), CAP, &att, NULL, NULL) == false);
    assert(small[0] == '\0');

    // truncnuty job= pak platny job= -> posledni vyhrava (platny), true
    assert(job_state_parse("job=toolong\njob=ok\nattempts=1\n", small, sizeof(small), CAP, &att, NULL, NULL) == true);
    assert(strcmp(small, "ok") == 0 && att == 1);

    // platny job= pak truncnuty job= -> posledni vyhrava (truncnuty), false
    assert(job_state_parse("job=ok\njob=toolong\nattempts=1\n", small, sizeof(small), CAP, &att, NULL, NULL) == false);
    assert(small[0] == '\0');

    // prazdny / nesmyslny buffer -> false, defaulty
    assert(job_state_parse("", id, sizeof(id), CAP, &att, NULL, NULL) == false);
    assert(id[0] == '\0' && att == 0);
    assert(job_state_parse("garbage no equals\n", id, sizeof(id), CAP, &att, NULL, NULL) == false);
}

static void test_serialize(void)
{
    char out[64];
    int n = job_state_serialize("abc", 3, 0, out, sizeof(out));
    assert(n == (int)strlen(out));
    assert(strcmp(out, "job=abc\nattempts=3\norigin_fp=0\n") == 0);

    // prazdny id
    n = job_state_serialize("", 0, 0, out, sizeof(out));
    assert(strcmp(out, "job=\nattempts=0\norigin_fp=0\n") == 0);

    // NULL id -> prazdne
    n = job_state_serialize(NULL, 1, 0, out, sizeof(out));
    assert(strcmp(out, "job=\nattempts=1\norigin_fp=0\n") == 0);

    // maly buffer -> -1
    assert(job_state_serialize("abc", 3, 0, out, 5) == -1);

    // round-trip (bez zajmu o origin_fp)
    char id[128]; int att;
    job_state_serialize("rt123", 9, 0, out, sizeof(out));
    assert(job_state_parse(out, id, sizeof(id), CAP, &att, NULL, NULL) == true);
    assert(strcmp(id, "rt123") == 0 && att == 9);

    // round-trip origin_fp
    uint32_t fp; bool hf;
    job_state_serialize("rt456", 2, 0xDEADBEEFu, out, sizeof(out));
    assert(job_state_parse(out, id, sizeof(id), CAP, &att, &fp, &hf) == true);
    assert(strcmp(id, "rt456") == 0 && att == 2 && hf == true && fp == 0xDEADBEEFu);

    // stary .job bez origin_fp (pred T3) -> has_origin=false, fp=0 (backward-compat)
    assert(job_state_parse("job=abc\nattempts=2\n", id, sizeof(id), CAP, &att, &fp, &hf) == true);
    assert(strcmp(id, "abc") == 0 && att == 2 && hf == false && fp == 0);
}

static void test_backoff(void)
{
    // base 15000, cap 300000
    assert(job_backoff_ms(1, 15000, 300000) == 15000);
    assert(job_backoff_ms(2, 15000, 300000) == 30000);
    assert(job_backoff_ms(3, 15000, 300000) == 60000);
    assert(job_backoff_ms(4, 15000, 300000) == 120000);
    assert(job_backoff_ms(5, 15000, 300000) == 240000);
    assert(job_backoff_ms(6, 15000, 300000) == 300000);   // cap
    assert(job_backoff_ms(100, 15000, 300000) == 300000);  // cap, bez UB
    assert(job_backoff_ms(0, 15000, 300000) == 15000);     // n<1 -> base
    assert(job_backoff_ms(-5, 15000, 300000) == 15000);
    // poll cadence stejny vzorec
    assert(job_poll_cadence_ms(1, 3000, 30000) == 3000);
    assert(job_poll_cadence_ms(4, 3000, 30000) == 24000);
    assert(job_poll_cadence_ms(5, 3000, 30000) == 30000);  // cap
    assert(job_poll_cadence_ms(999, 3000, 30000) == 30000);
}

static void test_give_up(void)
{
    assert(job_should_give_up(19, 20) == false);
    assert(job_should_give_up(20, 20) == true);
    assert(job_should_give_up(21, 20) == true);
}

static void test_pick_due(void)
{
    // prazdne -> -1
    assert(job_pick_due(NULL, 0, 1000) == -1);

    job_due_entry_t e3[3] = {
        { "rec_0003.wav", 0 },     // due now
        { "rec_0001.wav", 0 },     // due now, nejstarsi jmenem
        { "rec_0002.wav", 0 },
    };
    // vse due -> nejstarsi jmenem = index 1
    assert(job_pick_due(e3, 3, 1000) == 1);

    job_due_entry_t e2[2] = {
        { "rec_0001.wav", 5000 },  // due v budoucnu
        { "rec_0002.wav", 500 },   // due <= now
    };
    // pri now=1000 je due jen index 1
    assert(job_pick_due(e2, 2, 1000) == 1);

    // nic neni due -> -1
    job_due_entry_t e1[1] = { { "rec_0001.wav", 9999 } };
    assert(job_pick_due(e1, 1, 1000) == -1);

    // due_us==0 je due i pri now=0
    job_due_entry_t e0[1] = { { "rec_0001.wav", 0 } };
    assert(job_pick_due(e0, 1, 0) == 0);
}

// .job soubory zapsane starsim firmwarem (beze zmeny formatu).
static void test_old_job_files(void)
{
    char id[128];
    int at;
    uint32_t fp;
    bool has;
    assert(job_state_parse("job=0b6f1c9e-1111-2222-3333-444455556666\nattempts=3\norigin_fp=453761427\n",
                           id, sizeof(id), 20, &at, &fp, &has));
    assert(strcmp(id, "0b6f1c9e-1111-2222-3333-444455556666") == 0);
    assert(at == 3 && has && fp == 453761427u);
    // jeste starsi bez origin_fp
    assert(job_state_parse("job=abc\nattempts=19\n", id, sizeof(id), 20, &at, &fp, &has));
    assert(strcmp(id, "abc") == 0 && at == 19 && !has);
    // neuspesny upload: prazdne id, jen pocet pokusu
    assert(job_state_parse("job=\nattempts=5\norigin_fp=1\n", id, sizeof(id), 20, &at, &fp, &has));
    assert(id[0] == '\0' && at == 5 && has);
}

int main(void)
{
    test_old_job_files();
    test_parse();
    test_serialize();
    test_backoff();
    test_give_up();
    test_pick_due();
    printf("job_sched: all asserts passed\n");
    return 0;
}

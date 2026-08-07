#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "job_sched.h"

#define CAP 20

static void test_parse(void)
{
    char id[128];
    int att;

    // validni oba klice
    assert(job_state_parse("job=abc123\nattempts=3\n", id, sizeof(id), CAP, &att) == true);
    assert(strcmp(id, "abc123") == 0 && att == 3);

    // prazdny job (upload retry stav)
    assert(job_state_parse("job=\nattempts=5\n", id, sizeof(id), CAP, &att) == true);
    assert(id[0] == '\0' && att == 5);

    // jen attempts (chybi job) - je to platny stav
    assert(job_state_parse("attempts=2\n", id, sizeof(id), CAP, &att) == true);
    assert(id[0] == '\0' && att == 2);

    // duplicitni klic -> posledni vyhrava
    assert(job_state_parse("job=aaa\njob=bbb\nattempts=1\n", id, sizeof(id), CAP, &att) == true);
    assert(strcmp(id, "bbb") == 0 && att == 1);

    // clamp attempts nad cap
    assert(job_state_parse("job=x\nattempts=999\n", id, sizeof(id), CAP, &att) == true);
    assert(att == CAP);

    // zaporne / necislo / castecne cislo -> 0
    assert(job_state_parse("job=x\nattempts=-4\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);
    assert(job_state_parse("job=x\nattempts=abc\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);
    assert(job_state_parse("job=x\nattempts=12abc\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);   // castecne numericke -> 0 (nesmi projit jako 12)

    // pretekajici cislo -> clamp na cap
    assert(job_state_parse("job=x\nattempts=99999999999\n", id, sizeof(id), CAP, &att) == true);
    assert(att == CAP);
    assert(job_state_parse("job=x\nattempts=999999999999999999999999\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);   // prilis dlouha hodnota (nevejde se do tmp[16]) -> malformed

    // prilis dlouha hodnota s garbagem (16 cislic + x) -> malformed
    assert(job_state_parse("job=x\nattempts=1111111111111111x\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);

    // prazdna hodnota attempts= -> malformed
    assert(job_state_parse("job=x\nattempts=\n", id, sizeof(id), CAP, &att) == true);
    assert(att == 0);

    // CRLF a neznamy radek
    assert(job_state_parse("job=y\r\nfoo=bar\r\nattempts=7\r\n", id, sizeof(id), CAP, &att) == true);
    assert(strcmp(id, "y") == 0 && att == 7);

    // prilis dlouhy job_id -> truncate = malformed (false, prazdny id)
    char small[4];
    assert(job_state_parse("job=toolong\nattempts=1\n", small, sizeof(small), CAP, &att) == false);
    assert(small[0] == '\0');

    // truncnuty job= pak platny job= -> posledni vyhrava (platny), true
    assert(job_state_parse("job=toolong\njob=ok\nattempts=1\n", small, sizeof(small), CAP, &att) == true);
    assert(strcmp(small, "ok") == 0 && att == 1);

    // platny job= pak truncnuty job= -> posledni vyhrava (truncnuty), false
    assert(job_state_parse("job=ok\njob=toolong\nattempts=1\n", small, sizeof(small), CAP, &att) == false);
    assert(small[0] == '\0');

    // prazdny / nesmyslny buffer -> false, defaulty
    assert(job_state_parse("", id, sizeof(id), CAP, &att) == false);
    assert(id[0] == '\0' && att == 0);
    assert(job_state_parse("garbage no equals\n", id, sizeof(id), CAP, &att) == false);
}

static void test_serialize(void)
{
    char out[64];
    int n = job_state_serialize("abc", 3, out, sizeof(out));
    assert(n == (int)strlen(out));
    assert(strcmp(out, "job=abc\nattempts=3\n") == 0);

    // prazdny id
    n = job_state_serialize("", 0, out, sizeof(out));
    assert(strcmp(out, "job=\nattempts=0\n") == 0);

    // NULL id -> prazdne
    n = job_state_serialize(NULL, 1, out, sizeof(out));
    assert(strcmp(out, "job=\nattempts=1\n") == 0);

    // maly buffer -> -1
    assert(job_state_serialize("abc", 3, out, 5) == -1);

    // round-trip
    char id[128]; int att;
    job_state_serialize("rt123", 9, out, sizeof(out));
    assert(job_state_parse(out, id, sizeof(id), CAP, &att) == true);
    assert(strcmp(id, "rt123") == 0 && att == 9);
}

int main(void)
{
    test_parse();
    test_serialize();
    printf("job_sched (parse/serialize): all asserts passed\n");
    return 0;
}

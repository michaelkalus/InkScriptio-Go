// Host test automatickeho uspani.
#include <stdio.h>
#include "auto_sleep.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define S(x) ((int64_t)(x) * 1000000)

// Krok po 2 s od `from` do `to`; vraci cas prvniho uspani v s, nebo -1.
static int run(auto_sleep_t *s, auto_sleep_in_t in, int from, int to)
{
    for (int t = from; t <= to; t += 2) {
        in.now_us = S(t);
        if (auto_sleep_step(s, &in)) { return t; }
    }
    return -1;
}

int main(void)
{
    const auto_sleep_in_t idle = { .timeout_us = S(600) };

    // necinnost od startu; stisk ji posune
    auto_sleep_t s = { 0 };
    CHECK(run(&s, idle, 0, 2000) == 600);
    s = (auto_sleep_t){ 0 };
    auto_sleep_in_t in = idle;
    in.activity_us = S(500);
    CHECK(run(&s, in, 500, 2000) == 1100);

    // vypnuto
    s = (auto_sleep_t){ 0 };
    in = idle; in.timeout_us = 0;
    CHECK(run(&s, in, 0, 100000) == -1);

    // uspani nevyslo -> dalsi pokus za 30 s
    s = (auto_sleep_t){ 0 };
    CHECK(run(&s, idle, 0, 2000) == 600 && run(&s, idle, 602, 2000) == 630);

    // nahravani/odesilani brani vzdy, po skonceni jeste 30 s klid
    s = (auto_sleep_t){ 0 };
    in = idle; in.busy = true;
    CHECK(run(&s, in, 0, 20000) == -1);
    CHECK(run(&s, idle, 20002, 21000) == 20030);

    // cekani na prepis brani nejvys hodinu
    s = (auto_sleep_t){ 0 };
    in = idle; in.waiting = true;
    CHECK(run(&s, in, 0, 3598) == -1 && run(&s, in, 3600, 5000) == 3628);

    // nabijeni brani; odpojeni zacina novou necinnost
    s = (auto_sleep_t){ 0 };
    in = idle; in.charging = true;
    CHECK(run(&s, in, 0, 20000) == -1);
    CHECK(run(&s, idle, 20002, 30000) == 20600);

    // slaba baterie: po minute, i kdyz je uspani vypnute nebo se ceka na prepis
    s = (auto_sleep_t){ 0 };
    in = idle; in.low_batt = true; in.waiting = true; in.timeout_us = 0;
    CHECK(run(&s, in, 0, 2000) == 60);
    s = (auto_sleep_t){ 0 };
    in.busy = true;
    CHECK(run(&s, in, 0, 2000) == -1);

    printf(fails ? "auto_sleep: %d FAIL\n" : "auto_sleep: OK\n", fails);
    return fails ? 1 : 0;
}

// Host test rozhodovani po chybe + spolecneho cekani (429 / vypnute API).
#include <assert.h>
#include <stdio.h>
#include "job_policy.h"

#define CAP 20
#define S(x) ((int64_t)(x) * 1000000)

static void test_action(void)
{
    // 409 duplicate: konec uz po prvnim pokusu, zadne opakovani
    assert(job_failure_action(SVC_ERRC_DUPLICATE, true, 1, CAP) == JOB_ACT_DUPLICATE);
    // u dotazu na stav server duplicate neposila -> bezna chyba
    assert(job_failure_action(SVC_ERRC_DUPLICATE, false, 1, CAP) == JOB_ACT_RETRY);
    // docasne chyby nikdy nevzdaji, ani na hranici a za ni
    for (int a = 1; a < 3 * CAP; a++) {
        for (int up = 0; up < 2; up++) {
            assert(job_failure_action(SVC_ERRC_RATE_LIMITED, up, a, CAP) == JOB_ACT_HOLD);
            assert(job_failure_action(SVC_ERRC_API_DISABLED, up, a, CAP) == JOB_ACT_HOLD);
        }
    }
    // ostatni beze zmeny
    svc_err_class_t old[] = { SVC_ERRC_NONE, SVC_ERRC_TRANSPORT, SVC_ERRC_TLS,
                              SVC_ERRC_HTTP_4XX, SVC_ERRC_HTTP_5XX, SVC_ERRC_WRITE };
    for (unsigned i = 0; i < sizeof(old) / sizeof(old[0]); i++) {
        assert(job_failure_action(old[i], true, CAP - 1, CAP) == JOB_ACT_RETRY);
        assert(job_failure_action(old[i], true, CAP, CAP) == JOB_ACT_GIVE_UP);
    }
}

static void test_rate_limit(void)
{
    net_hold_t h = {0};
    assert(net_hold_until(&h, true, 0) == 0 && net_hold_until(&h, false, 0) == 0);

    // nahravani: 1, 2, 4, 8, 15, 15 minut
    int want[] = { 60, 120, 240, 480, 900, 900, 900 };
    int64_t t = S(5);
    for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        net_hold_fail(&h, SVC_ERRC_RATE_LIMITED, true, t);
        assert(net_hold_until(&h, true, t) == t + S(want[i]));
        assert(net_hold_until(&h, false, t) == 0);          // dotazy na stav jedou dal
        t += S(want[i]);
        assert(net_hold_until(&h, true, t) == 0);           // presne na konci uz ne
    }
    for (int i = 0; i < 1000; i++) {
        net_hold_fail(&h, SVC_ERRC_RATE_LIMITED, true, t);  // zadne preteceni
    }
    assert(net_hold_until(&h, true, t) == t + S(900));

    // uspesny dotaz na stav limit nahravani nerusi, uspesne nahrani ano
    net_hold_ok(&h, false);
    assert(net_hold_until(&h, true, t) == t + S(900));
    net_hold_ok(&h, true);
    assert(net_hold_until(&h, true, t) == 0);
    net_hold_fail(&h, SVC_ERRC_RATE_LIMITED, true, t);
    assert(net_hold_until(&h, true, t) == t + S(60));       // zase od zacatku

    // limit dotazu: vzdy 60 s a jen dotazy
    net_hold_t p = {0};
    net_hold_fail(&p, SVC_ERRC_RATE_LIMITED, false, 0);
    net_hold_fail(&p, SVC_ERRC_RATE_LIMITED, false, 0);
    assert(net_hold_until(&p, false, 0) == S(60) && net_hold_until(&p, true, 0) == 0);
}

static void test_disabled(void)
{
    net_hold_t h = {0};
    net_hold_fail(&h, SVC_ERRC_API_DISABLED, true, 0);
    assert(h.disabled);
    assert(net_hold_until(&h, true, 0) == S(60) && net_hold_until(&h, false, 0) == S(60));

    // sonda: porad vypnuto -> delsi cekani, WAV se neposila
    assert(!net_hold_probe(&h, SVC_ERRC_API_DISABLED, S(60)));
    assert(h.disabled && net_hold_until(&h, true, S(60)) == S(60 + 120));
    // sonda nic nezjistila -> za 60 s znovu, WAV se neposila
    svc_err_class_t unk[] = { SVC_ERRC_TRANSPORT, SVC_ERRC_TLS, SVC_ERRC_HTTP_5XX, SVC_ERRC_RATE_LIMITED };
    for (unsigned i = 0; i < sizeof(unk) / sizeof(unk[0]); i++) {
        assert(!net_hold_probe(&h, unk[i], S(1000)));
        assert(h.disabled && net_hold_until(&h, true, S(1000)) == S(1060));
        assert(net_hold_until(&h, false, S(1000)) == 0);    // dotazy na stav neblokuje
    }
    // zapnuto -> nahravat
    assert(net_hold_probe(&h, SVC_ERRC_NONE, S(2000)));
    assert(!h.disabled && net_hold_until(&h, true, S(2000)) == 0);
    net_hold_fail(&h, SVC_ERRC_API_DISABLED, true, S(2000));
    assert(net_hold_until(&h, true, S(2000)) == S(2060));   // rada zacina znovu

    // zruseny klic: API bezi, chybu vyresi bezny upload s pocitanim pokusu
    assert(net_hold_probe(&h, SVC_ERRC_HTTP_4XX, S(2060)) && !h.disabled);
    h = (net_hold_t){0};

    // dotaz na stav prosel -> API je zapnute i pro nahravani
    net_hold_fail(&h, SVC_ERRC_API_DISABLED, false, 0);
    net_hold_ok(&h, false);
    assert(!h.disabled && net_hold_until(&h, true, 0) == 0);

    // 429 znamena, ze API je zapnute, ale limit nahravani plati
    net_hold_fail(&h, SVC_ERRC_API_DISABLED, true, 0);
    net_hold_fail(&h, SVC_ERRC_RATE_LIMITED, true, 0);
    assert(!h.disabled && net_hold_until(&h, true, 0) == S(60) && net_hold_until(&h, false, 0) == 0);
}

int main(void)
{
    test_action();
    test_rate_limit();
    test_disabled();
    printf("job_policy: all asserts passed\n");
    return 0;
}

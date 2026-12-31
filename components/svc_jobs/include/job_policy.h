// job_policy - cista logika reakce na chybu uploadu/pollu a spolecneho cekani
// cele fronty (429, vypnute API). Bez ESP-IDF (host-testovatelne).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "http_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    JOB_ACT_RETRY = 0,   // zapocitat pokus, zkusit po backoffu
    JOB_ACT_GIVE_UP,     // pokusy vycerpany -> .err
    JOB_ACT_DUPLICATE,   // nahravka uz na serveru je, prepis je na webu -> konec
    JOB_ACT_HOLD,        // docasne: pokus NEzapocitat, na SD nic nemenit, pockat
} job_action_t;

// attempts_after = pocet pokusu vcetne prave neuspesneho.
job_action_t job_failure_action(svc_err_class_t ec, bool is_upload,
                                int attempts_after, int cap);

// Spolecne cekani. Limity serveru plati na uzivatele a vypnute API na cely
// server, proto plati pro celou frontu, ne pro jednu nahravku. Jen v RAM (po
// restartu se zkusi hned). Casy = uptime us; {0} = zadne cekani.
typedef struct {
    int64_t disabled_until_us;   // vypnute API: plati pro upload i poll
    int64_t upload_until_us;     // 429 na nahravani (20/h)
    int64_t poll_until_us;       // 429 na dotazy (120/min)
    int     disabled_n;
    int     upload_n;
    bool    disabled;            // API bylo vypnute -> pred uploadem levna sonda
} net_hold_t;

// Zaznamena RATE_LIMITED / API_DISABLED (ostatni tridy ignoruje).
void net_hold_fail(net_hold_t *h, svc_err_class_t ec, bool is_upload, int64_t now_us);

// Server pozadavek prijal (2xx nebo 409 duplicate).
void net_hold_ok(net_hold_t *h, bool is_upload);

// Konec cekani pro danou fazi, 0 = nic nebrani.
int64_t net_hold_until(const net_hold_t *h, bool is_upload, int64_t now_us);

// Vysledek sondy (ping) po vypnutem API. true = smi se nahravat.
bool net_hold_probe(net_hold_t *h, svc_err_class_t ec, int64_t now_us);

#ifdef __cplusplus
}
#endif

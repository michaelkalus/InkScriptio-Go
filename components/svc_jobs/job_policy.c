#include "job_policy.h"
#include <stddef.h>

// Server posila Retry-After vzdy 60 s. Limit nahravani je ale hodinovy, proto
// se cekani prodluzuje az na 15 minut.
#define HOLD_BASE_S  60
#define HOLD_CAP_S   900

job_action_t job_failure_action(svc_err_class_t ec, bool is_upload,
                                int attempts_after, int cap)
{
    if (ec == SVC_ERRC_RATE_LIMITED || ec == SVC_ERRC_API_DISABLED) {
        return JOB_ACT_HOLD;
    }
    if (ec == SVC_ERRC_DUPLICATE && is_upload) {
        return JOB_ACT_DUPLICATE;
    }
    return (attempts_after >= cap) ? JOB_ACT_GIVE_UP : JOB_ACT_RETRY;
}

static int64_t s_to_us(int s)
{
    return (int64_t)s * 1000000;
}

// 60, 120, 240, 480, 900, 900... Posune citac (se stropem, nepretece).
static int64_t next_step_us(int *n)
{
    int s = HOLD_BASE_S << *n;
    if (s >= HOLD_CAP_S) {
        return s_to_us(HOLD_CAP_S);
    }
    (*n)++;
    return s_to_us(s);
}

static void clear_disabled(net_hold_t *h)
{
    h->disabled = false;
    h->disabled_n = 0;
    h->disabled_until_us = 0;
}

void net_hold_fail(net_hold_t *h, svc_err_class_t ec, bool is_upload, int64_t now_us)
{
    if (ec == SVC_ERRC_API_DISABLED) {
        h->disabled = true;
        h->disabled_until_us = now_us + next_step_us(&h->disabled_n);
    } else if (ec == SVC_ERRC_RATE_LIMITED) {
        clear_disabled(h);   // server limit hlasi az za kontrolou, ze API bezi
        if (is_upload) {
            h->upload_until_us = now_us + next_step_us(&h->upload_n);
        } else {
            h->poll_until_us = now_us + s_to_us(HOLD_BASE_S);
        }
    }
}

void net_hold_ok(net_hold_t *h, bool is_upload)
{
    clear_disabled(h);
    if (is_upload) {
        h->upload_n = 0;
        h->upload_until_us = 0;
    } else {
        h->poll_until_us = 0;
    }
}

int64_t net_hold_until(const net_hold_t *h, bool is_upload, int64_t now_us)
{
    int64_t u = is_upload ? h->upload_until_us : h->poll_until_us;
    if (h->disabled_until_us > u) {
        u = h->disabled_until_us;
    }
    return (u > now_us) ? u : 0;
}

bool net_hold_probe(net_hold_t *h, svc_err_class_t ec, int64_t now_us)
{
    switch (ec) {
        case SVC_ERRC_API_DISABLED:
            net_hold_fail(h, ec, true, now_us);
            return false;
        case SVC_ERRC_RATE_LIMITED:   // limit sondy, ne nahravani
        case SVC_ERRC_TRANSPORT:
        case SVC_ERRC_TLS:
        case SVC_ERRC_HTTP_5XX:
            // nic se nezjistilo: znovu za minutu. Jen nahravani - dotazy na stav
            // maji vlastni limit a samy poznaji, ze API bezi.
            h->upload_until_us = now_us + s_to_us(HOLD_BASE_S);
            return false;
        default:
            // 2xx = bezi; jine 4xx (napr. zruseny klic) = chybu nahlasi a
            // pokusy spocita bezny upload
            clear_disabled(h);
            return true;
    }
}

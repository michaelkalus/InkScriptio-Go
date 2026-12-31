#include "del_policy.h"

#include <stdio.h>
#include "fnv1a.h"

unsigned del_allowed(const del_view_t *v)
{
    if (v->busy || v->io_error || v->leftover || (!v->wav && !v->txt)) {
        return 0;
    }
    if (v->wav && v->txt) {
        // "Jen prepis" si musi zapamatovat txt=off, do poskozeneho .inf to nejde.
        return DEL_ALL | DEL_WAV | (v->inf_bad ? 0u : (unsigned)DEL_TXT);
    }
    if (v->txt) {
        return DEL_ALL;
    }
    return (v->state == JOB_UI_PENDING && !v->no_server) ? 0 : DEL_ALL;
}

bool del_needs_warning(const del_view_t *v)
{
    return !(v->wav && v->txt && v->txt_size > 0);
}

uint32_t del_stamp(const del_view_t *v, store_id_t id, uint32_t boot_nonce)
{
    char s[128];
    snprintf(s, sizeof(s), "%d:%d:%lx:%d%d%d%d%d%d%d:%d:%lx:%lx:%lx:%lx",
             (int)id.kind, id.index, (unsigned long)boot_nonce,
             v->wav, v->txt, v->io_error, v->inf_bad, v->leftover, v->no_server, v->openai,
             (int)v->state, (unsigned long)v->wav_size, (unsigned long)v->txt_size,
             (unsigned long)v->wav_time, (unsigned long)v->txt_time);
    return fsutil_fnv1a_str(s);
}

int del_order(del_what_t what, store_ext_t out[5])
{
    switch (what) {
    case DEL_ALL:
        out[0] = STORE_WAV;
        out[1] = STORE_JOB;
        out[2] = STORE_ERR;
        out[3] = STORE_TXT;
        out[4] = STORE_INF;
        return 5;
    case DEL_WAV:
        out[0] = STORE_WAV;
        return 1;
    case DEL_TXT:
        out[0] = STORE_TXT;
        return 1;
    default:
        return 0;
    }
}

#include "job_sched.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

bool job_state_parse(const char *buf, char *job_id_out, size_t id_len,
                     int attempts_cap, int *attempts_out)
{
    if (job_id_out != NULL && id_len > 0) {
        job_id_out[0] = '\0';
    }
    if (attempts_out != NULL) {
        *attempts_out = 0;
    }
    if (buf == NULL || job_id_out == NULL || id_len == 0 || attempts_out == NULL) {
        return false;
    }

    bool seen_key = false;
    bool last_job_truncated = false;   // truncnut byl POSLEDNI videny job= (per-vyskyt)
    const char *p = buf;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t line_len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);
        // orizni trailing \r / mezera / tab
        size_t ll = line_len;
        while (ll > 0 && (p[ll - 1] == '\r' || p[ll - 1] == ' ' || p[ll - 1] == '\t')) {
            ll--;
        }
        const char *eq = memchr(p, '=', ll);
        if (eq != NULL) {
            size_t klen = (size_t)(eq - p);
            const char *val = eq + 1;
            size_t vlen = ll - klen - 1;
            if (klen == 3 && strncmp(p, "job", 3) == 0) {
                // duplicitni klic -> posledni vyhrava; truncation resime per-vyskyt
                if (vlen >= id_len) {
                    job_id_out[0] = '\0';
                    last_job_truncated = true;
                } else {
                    memcpy(job_id_out, val, vlen);
                    job_id_out[vlen] = '\0';
                    last_job_truncated = false;
                }
                seen_key = true;
            } else if (klen == 8 && strncmp(p, "attempts", 8) == 0) {
                char tmp[16];
                if (vlen == 0 || vlen >= sizeof(tmp)) {
                    // prazdne NEBO prilis dlouhe (nevejde se) = malformed -> 0
                    *attempts_out = 0;
                } else {
                    memcpy(tmp, val, vlen);
                    tmp[vlen] = '\0';
                    char *end = NULL;
                    long a = strtol(tmp, &end, 10);
                    // cely retezec musi byt cislo (jinak 0)
                    if (end == tmp || *end != '\0') {
                        a = 0;
                    }
                    if (a < 0) {
                        a = 0;
                    }
                    if (a > attempts_cap) {
                        a = attempts_cap;
                    }
                    *attempts_out = (int)a;
                }
                seen_key = true;
            }
        }
        if (nl == NULL) {
            break;
        }
        p = nl + 1;
    }

    // false jen kdyz POSLEDNI job= byl truncnuty (job_id neni pouzitelne)
    if (last_job_truncated) {
        return false;
    }
    return seen_key;
}

int job_state_serialize(const char *job_id, int attempts,
                        char *out, size_t out_len)
{
    if (out == NULL) {
        return -1;
    }
    int r = snprintf(out, out_len, "job=%s\nattempts=%d\n",
                     (job_id != NULL) ? job_id : "", attempts);
    if (r < 0 || (size_t)r >= out_len) {
        return -1;
    }
    return r;
}

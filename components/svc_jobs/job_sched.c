#include "job_sched.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>

bool job_state_parse(const char *buf, char *job_id_out, size_t id_len,
                     int attempts_cap, int *attempts_out,
                     uint32_t *origin_fp_out, bool *has_origin_out)
{
    if (job_id_out != NULL && id_len > 0) {
        job_id_out[0] = '\0';
    }
    if (attempts_out != NULL) {
        *attempts_out = 0;
    }
    if (origin_fp_out != NULL) {
        *origin_fp_out = 0;
    }
    if (has_origin_out != NULL) {
        *has_origin_out = false;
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
            } else if (klen == 9 && strncmp(p, "origin_fp", 9) == 0) {
                char tmp[16];
                if (vlen == 0 || vlen >= sizeof(tmp)) {
                    // prazdne NEBO prilis dlouhe (nevejde se) = malformed -> 0/false
                    if (origin_fp_out != NULL) {
                        *origin_fp_out = 0;
                    }
                    if (has_origin_out != NULL) {
                        *has_origin_out = false;
                    }
                } else {
                    memcpy(tmp, val, vlen);
                    tmp[vlen] = '\0';
                    char *end = NULL;
                    unsigned long fpv = strtoul(tmp, &end, 10);
                    if (end == tmp || *end != '\0') {
                        // necislo -> malformed -> 0/false
                        if (origin_fp_out != NULL) {
                            *origin_fp_out = 0;
                        }
                        if (has_origin_out != NULL) {
                            *has_origin_out = false;
                        }
                    } else {
                        if (origin_fp_out != NULL) {
                            *origin_fp_out = (uint32_t)fpv;
                        }
                        if (has_origin_out != NULL) {
                            *has_origin_out = true;
                        }
                    }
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

int job_state_serialize(const char *job_id, int attempts, uint32_t origin_fp,
                        char *out, size_t out_len)
{
    if (out == NULL) {
        return -1;
    }
    int r = snprintf(out, out_len, "job=%s\nattempts=%d\norigin_fp=%u\n",
                     (job_id != NULL) ? job_id : "", attempts, (unsigned)origin_fp);
    if (r < 0 || (size_t)r >= out_len) {
        return -1;
    }
    return r;
}

static int shift_capped(int base_ms, int n, int cap_ms)
{
    if (base_ms <= 0) {
        return 0;
    }
    int e = (n < 1) ? 0 : (n - 1);
    if (e > 30) {
        e = 30;   // strop exponentu; vysledek se stejne srazi na cap
    }
    // 64-bit mezivypocet: base_ms<2^19, e<=30 -> max 2^49, nepretece
    // (na ESP32-S3 je int/long 32-bit, tady je int64_t nutny).
    int64_t v = (int64_t)base_ms << e;
    if (v > (int64_t)cap_ms) {
        v = cap_ms;
    }
    return (int)v;
}

int job_backoff_ms(int attempts, int base_ms, int cap_ms)
{
    return shift_capped(base_ms, attempts, cap_ms);
}

int job_poll_cadence_ms(int poll_iter, int base_ms, int cap_ms)
{
    return shift_capped(base_ms, poll_iter, cap_ms);
}

bool job_should_give_up(int attempts, int cap)
{
    return attempts >= cap;
}

int job_pick_due(const job_due_entry_t *entries, int n, int64_t now_us)
{
    int best = -1;
    for (int i = 0; i < n; i++) {
        if (entries[i].name == NULL) {
            continue;
        }
        if (entries[i].due_us > now_us) {
            continue;
        }
        if (best < 0 || strcmp(entries[i].name, entries[best].name) < 0) {
            best = i;
        }
    }
    return best;
}

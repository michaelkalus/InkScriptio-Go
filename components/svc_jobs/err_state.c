#include "err_state.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

typedef struct {
    err_class_t cls;
    const char *name;
} err_class_entry_t;

static const err_class_entry_t s_classes[] = {
    { ERR_CLASS_TRANSPORT, "transport" },
    { ERR_CLASS_TLS,       "tls" },
    { ERR_CLASS_4XX,       "4xx" },
    { ERR_CLASS_5XX,       "5xx" },
    { ERR_CLASS_WRITE,     "write" },
    { ERR_CLASS_SERVER,    "server" },
    { ERR_CLASS_DUPLICATE, "duplicate" },
};
#define ERR_CLASS_COUNT (sizeof(s_classes) / sizeof(s_classes[0]))

const char *err_class_str(err_class_t c)
{
    for (size_t i = 0; i < ERR_CLASS_COUNT; i++) {
        if (s_classes[i].cls == c) {
            return s_classes[i].name;
        }
    }
    return "transport";   // nemelo by nastat pro platnou err_class_t
}

bool err_class_from_str(const char *s, err_class_t *out)
{
    if (s == NULL) {
        return false;
    }
    for (size_t i = 0; i < ERR_CLASS_COUNT; i++) {
        if (strcmp(s, s_classes[i].name) == 0) {
            if (out != NULL) {
                *out = s_classes[i].cls;
            }
            return true;
        }
    }
    return false;
}

int err_state_serialize(err_class_t cls, int64_t ts, bool ts_valid, int attempts,
                        uint32_t origin_fp, char *out, size_t out_len)
{
    if (out == NULL) {
        return -1;
    }
    int r = snprintf(out, out_len,
                     "class=%s\nts=%lld\nts_valid=%d\nattempts=%d\norigin_fp=%u\n",
                     err_class_str(cls), (long long)ts, ts_valid ? 1 : 0, attempts,
                     (unsigned)origin_fp);
    if (r < 0 || (size_t)r >= out_len) {
        return -1;
    }
    return r;
}

// Orizne trailing \r / mezera / tab z [p, p+len).
static size_t trim_trailing(const char *p, size_t len)
{
    while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) {
        len--;
    }
    return len;
}

// Zkopiruje [val, val+vlen) do tmp (max cap-1 znaku + NUL). Vraci false kdyz
// se nevejde.
static bool copy_to_tmp(const char *val, size_t vlen, char *tmp, size_t cap)
{
    if (vlen >= cap) {
        return false;
    }
    memcpy(tmp, val, vlen);
    tmp[vlen] = '\0';
    return true;
}

err_parse_result_t err_state_parse(const char *buf, err_class_t *cls, int64_t *ts,
                                   bool *ts_valid, int *attempts, uint32_t *origin_fp,
                                   bool *has_origin)
{
    // defaulty
    if (cls != NULL) {
        *cls = ERR_CLASS_TRANSPORT;
    }
    if (ts != NULL) {
        *ts = 0;
    }
    if (ts_valid != NULL) {
        *ts_valid = false;
    }
    if (attempts != NULL) {
        *attempts = 0;
    }
    if (origin_fp != NULL) {
        *origin_fp = 0;
    }
    if (has_origin != NULL) {
        *has_origin = false;
    }
    if (buf == NULL) {
        return ERR_PARSE_LEGACY;
    }

    bool seen_any_key = false;   // aspon jeden z class/ts/ts_valid/attempts/origin_fp
    bool malformed = false;

    bool seen_class = false;
    bool class_ok = false;
    bool seen_ts = false;
    bool ts_ok = false;
    bool seen_attempts = false;
    bool attempts_ok = false;

    const char *p = buf;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t line_len = (nl != NULL) ? (size_t)(nl - p) : strlen(p);
        size_t ll = trim_trailing(p, line_len);
        const char *eq = memchr(p, '=', ll);
        if (eq != NULL) {
            size_t klen = (size_t)(eq - p);
            const char *val = eq + 1;
            size_t vlen = ll - klen - 1;
            char tmp[32];

            if (klen == 5 && strncmp(p, "class", 5) == 0) {
                seen_any_key = true;
                seen_class = true;
                err_class_t parsed;
                if (copy_to_tmp(val, vlen, tmp, sizeof(tmp)) &&
                    err_class_from_str(tmp, &parsed)) {
                    class_ok = true;
                    if (cls != NULL) {
                        *cls = parsed;
                    }
                } else {
                    malformed = true;
                }
            } else if (klen == 2 && strncmp(p, "ts", 2) == 0) {
                seen_any_key = true;
                seen_ts = true;
                if (copy_to_tmp(val, vlen, tmp, sizeof(tmp)) && vlen > 0) {
                    char *end = NULL;
                    long long v = strtoll(tmp, &end, 10);
                    if (end != tmp && *end == '\0') {
                        ts_ok = true;
                        if (ts != NULL) {
                            *ts = (int64_t)v;
                        }
                    } else {
                        malformed = true;
                    }
                } else {
                    malformed = true;
                }
            } else if (klen == 8 && strncmp(p, "ts_valid", 8) == 0) {
                seen_any_key = true;
                if (copy_to_tmp(val, vlen, tmp, sizeof(tmp)) && vlen > 0) {
                    char *end = NULL;
                    long v = strtol(tmp, &end, 10);
                    if (end != tmp && *end == '\0') {
                        if (ts_valid != NULL) {
                            *ts_valid = (v != 0);
                        }
                    } else {
                        malformed = true;
                    }
                } else {
                    malformed = true;
                }
            } else if (klen == 8 && strncmp(p, "attempts", 8) == 0) {
                seen_any_key = true;
                seen_attempts = true;
                if (copy_to_tmp(val, vlen, tmp, sizeof(tmp)) && vlen > 0) {
                    char *end = NULL;
                    long v = strtol(tmp, &end, 10);
                    if (end != tmp && *end == '\0') {
                        attempts_ok = true;
                        if (attempts != NULL) {
                            *attempts = (int)v;
                        }
                    } else {
                        malformed = true;
                    }
                } else {
                    malformed = true;
                }
            } else if (klen == 9 && strncmp(p, "origin_fp", 9) == 0) {
                seen_any_key = true;
                if (copy_to_tmp(val, vlen, tmp, sizeof(tmp)) && vlen > 0) {
                    char *end = NULL;
                    unsigned long v = strtoul(tmp, &end, 10);
                    if (end != tmp && *end == '\0') {
                        if (origin_fp != NULL) {
                            *origin_fp = (uint32_t)v;
                        }
                        if (has_origin != NULL) {
                            *has_origin = true;
                        }
                    } else {
                        malformed = true;
                    }
                } else {
                    malformed = true;
                }
            }
            // neznamy klic se ignoruje (nemeni seen_any_key/malformed)
        }
        if (nl == NULL) {
            break;
        }
        p = nl + 1;
    }

    if (!seen_any_key) {
        return ERR_PARSE_LEGACY;
    }
    // STRUCTURED vyzaduje rozpoznanou class A ciselne ts A attempts.
    if (malformed || !seen_class || !class_ok || !seen_ts || !ts_ok ||
        !seen_attempts || !attempts_ok) {
        return ERR_PARSE_MALFORMED;
    }
    return ERR_PARSE_STRUCTURED;
}

err_disposition_t err_disposition(err_class_t cls, int64_t ts, bool ts_valid,
                                  uint32_t origin_fp, bool has_origin,
                                  int64_t now, bool now_valid, int64_t cooldown_s,
                                  uint32_t current_fp)
{
    if (cls == ERR_CLASS_DUPLICATE) {
        return ERR_DISPOSITION_ON_WEB;
    }
    if (has_origin && origin_fp != current_fp) {
        return ERR_DISPOSITION_RETRY;
    }
    if (cls == ERR_CLASS_4XX) {
        return ERR_DISPOSITION_PARKED;
    }
    if (!ts_valid || !now_valid || now < ts) {
        return ERR_DISPOSITION_RETRY;
    }
    if (now - ts >= cooldown_s) {
        return ERR_DISPOSITION_RETRY;
    }
    return ERR_DISPOSITION_COOLING;
}

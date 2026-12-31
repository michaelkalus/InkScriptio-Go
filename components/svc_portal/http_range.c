#include "http_range.h"

#include <stddef.h>
#include <strings.h>

// Reads digits; a number that does not fit stays at the maximum. false = no digit.
static bool number(const char **p, uint32_t *out)
{
    const char *s = *p;
    uint32_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        uint32_t d = (uint32_t)(*s - '0');
        v = v > (UINT32_MAX - d) / 10 ? UINT32_MAX : v * 10 + d;
    }
    bool any = s != *p;
    *p = s;
    *out = v;
    return any;
}

range_res_t http_range_parse(const char *hdr, uint32_t size, uint32_t *start, uint32_t *len)
{
    *start = 0;
    *len = size;
    if (hdr == NULL || strncasecmp(hdr, "bytes=", 6) != 0) {
        return RANGE_ALL;
    }
    const char *p = hdr + 6;
    while (*p == ' ') {
        p++;
    }
    uint32_t from, to;
    bool has_from = number(&p, &from);
    if (*p++ != '-') {
        return RANGE_ALL;
    }
    bool has_to = number(&p, &to);
    while (*p == ' ') {
        p++;
    }
    if (*p != '\0' || (!has_from && !has_to) || (has_from && has_to && to < from)) {
        return RANGE_ALL;
    }
    if (!has_from) {                        // the last "to" bytes
        if (to == 0 || size == 0) {
            return RANGE_BAD;
        }
        *len = to < size ? to : size;
        *start = size - *len;
        return RANGE_PART;
    }
    if (from >= size) {
        return RANGE_BAD;
    }
    if (!has_to || to >= size) {
        to = size - 1;
    }
    *start = from;
    *len = to - from + 1;
    return RANGE_PART;
}

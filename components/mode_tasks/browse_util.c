// browse_util - ciste helpery browse UI (viz browse_util.h).
#define _POSIX_C_SOURCE 200809L   // gmtime_r i pri -std=c11 (host)
#include "browse_util.h"

#include <stdio.h>

#define DATE_MIN_VALID ((time_t)1577836800)   // 2020-01-01T00:00:00Z

int browse_utf8_trim(const char *buf, int fill)
{
    if (buf == NULL || fill <= 0) {
        return fill < 0 ? 0 : fill;
    }
    const unsigned char *b = (const unsigned char *)buf;
    int i = fill - 1;
    int cont = 0;
    while (i >= 0 && cont < 3 && (b[i] & 0xC0) == 0x80) {   // continuation bajty od konce
        i--;
        cont++;
    }
    if (i < 0) {
        return fill;                 // jen continuation bajty -> neplatne, nerezat
    }
    unsigned char c = b[i];
    int need;
    if (c < 0x80) {
        return fill;                 // ASCII -> nic neuplneho
    } else if (c >= 0xC2 && c <= 0xDF) {
        need = 1;
    } else if (c >= 0xE0 && c <= 0xEF) {
        need = 2;
    } else if (c >= 0xF0 && c <= 0xF4) {
        need = 3;
    } else {
        return fill;                 // neplatny lead (0x80-0xC1, 0xF5+) -> nerezat
    }
    return (cont < need) ? i : fill; // neuplna platna sekvence -> odrizni od leadu
}

int browse_utf8_skip(const char *buf, int len)
{
    int i = 0;
    while (buf != NULL && i < len && i < 3 && ((unsigned char)buf[i] & 0xC0) == 0x80) {
        i++;
    }
    return i;
}

void browse_fmt_date(time_t t, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    struct tm tm;
    if (t < DATE_MIN_VALID || gmtime_r(&t, &tm) == NULL) {
        snprintf(out, cap, "--");
        return;
    }
    snprintf(out, cap, "%02d-%02d", tm.tm_mon + 1, tm.tm_mday);
}

int browse_list_first(int total, int selected, int rows, int prev_first)
{
    if (total <= 0 || rows <= 0) {
        return 0;
    }
    if (selected < 0) {
        selected = 0;
    }
    if (selected >= total) {
        selected = total - 1;
    }
    int first = prev_first;
    if (first > selected) {
        first = selected;
    }
    if (selected >= first + rows) {
        first = selected - rows + 1;
    }
    int max_first = total > rows ? total - rows : 0;
    if (first > max_first) {
        first = max_first;
    }
    if (first < 0) {
        first = 0;
    }
    return first;
}

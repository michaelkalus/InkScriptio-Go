#define _POSIX_C_SOURCE 200809L   // gmtime_r i pri -std=c11 (host)
#include "rec_text.h"

#include <stdio.h>
#include <string.h>

// U+00C0-U+017F -> zakladni pismeno; '*' = neni pismeno, nechat byt.
static const char BASE[] =
    "aaaaaaaceeeeiiiidnooooo*ouuuuyts"      // 00C0
    "aaaaaaaceeeeiiiidnooooo*ouuuuyty"      // 00E0
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllll"   // 0100
    "nnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";        // 0143
_Static_assert(sizeof(BASE) - 1 == 0x180 - 0xC0, "tabulka pismen");

static bool is_space(unsigned char c)
{
    return c <= ' ' || c == 0x7F;
}

// Upravi dalsi bajt textu. Vraci pocet bajtu v out (0-2).
static int fold(uint8_t *lead, bool *space, unsigned char c, char out[2])
{
    int n = 0;
    if (*lead != 0) {
        unsigned char l = *lead;
        *lead = 0;
        if ((c & 0xC0) == 0x80) {
            unsigned cp = ((unsigned)(l & 0x1F) << 6) | (c & 0x3F);
            if (cp >= 0x300 && cp <= 0x36F) {
                return 0;               // samostatna diakritika
            }
            if (cp >= 0xC0 && cp < 0x180 && BASE[cp - 0xC0] != '*') {
                out[0] = BASE[cp - 0xC0];
            } else {
                out[n++] = (char)l;
                out[n] = (char)c;
            }
            *space = false;
            return n + 1;
        }
        out[n++] = (char)l;             // useknuty znak: necha se a jde se dal
        *space = false;
    }
    if ((c >= 0xC3 && c <= 0xC5) || c == 0xCC || c == 0xCD) {
        *lead = c;
        return n;
    }
    if (is_space(c)) {
        if (!*space) {
            out[n++] = ' ';
        }
        *space = true;
        return n;
    }
    *space = false;
    out[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
    return n;
}

void rec_find_reset(rec_find_t *f)
{
    f->pos = 0;
    f->lead = 0;
    f->space = true;
}

bool rec_find_init(rec_find_t *f, const char *query)
{
    memset(f, 0, sizeof(*f));
    size_t ql = strlen(query);
    if (ql > REC_QUERY_MAX) {
        return false;
    }
    rec_find_reset(f);
    size_t n = 0;
    for (size_t i = 0; i < ql; i++) {
        char o[2];
        int k = fold(&f->lead, &f->space, (unsigned char)query[i], o);
        for (int j = 0; j < k; j++) {
            f->pat[n++] = o[j];
        }
    }
    if (n > 0 && f->pat[n - 1] == ' ') {
        n--;
    }
    f->pat[n] = '\0';
    size_t chars = 0;
    for (size_t i = 0; i < n; i++) {
        chars += ((unsigned char)f->pat[i] & 0xC0) != 0x80;
    }
    if (chars < 2) {
        return false;
    }
    // KMP: fail[i] = delka nejdelsi predpony, ktera je i priponou pat[0..i)
    for (size_t i = 1, k = 0; i < n; i++) {
        while (k > 0 && f->pat[i] != f->pat[k]) {
            k = f->fail[k];
        }
        if (f->pat[i] == f->pat[k]) {
            k++;
        }
        f->fail[i + 1] = (uint8_t)k;
    }
    f->len = (uint8_t)n;
    rec_find_reset(f);
    return true;
}

bool rec_find_feed(rec_find_t *f, const char *buf, size_t n)
{
    if (f->len == 0) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char o[2];
        int k = fold(&f->lead, &f->space, (unsigned char)buf[i], o);
        for (int j = 0; j < k; j++) {
            while (f->pos > 0 && f->pat[f->pos] != o[j]) {
                f->pos = f->fail[f->pos];
            }
            if (f->pat[f->pos] == o[j]) {
                f->pos++;
            }
            if (f->pos == f->len) {
                f->pos = f->fail[f->pos];
                return true;
            }
        }
    }
    return false;
}

size_t rec_cut(const char *buf, size_t n)
{
    for (size_t back = 1; back <= 3 && back <= n; back++) {
        unsigned char c = (unsigned char)buf[n - back];
        if ((c & 0xC0) == 0x80) {
            continue;
        }
        size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        return (need > back && n > back) ? n - back : n;
    }
    return n;
}

size_t rec_title(const char *buf, size_t n, char *out, size_t cap)
{
    if (cap == 0) {
        return 0;
    }
    n = rec_cut(buf, n);
    size_t o = 0;
    bool more = false;
    bool gap = false;
    for (size_t i = 0; i < n; i++) {
        if (is_space((unsigned char)buf[i])) {
            gap = (o > 0);
            continue;
        }
        if (o + (gap ? 2 : 1) >= cap) {
            more = true;
            break;
        }
        if (gap) {
            out[o++] = ' ';
            gap = false;
        }
        out[o++] = buf[i];
    }
    if (more && cap > 4) {
        o = o < cap - 4 ? o : cap - 4;
        o = rec_cut(out, o);
        memcpy(out + o, "...", 3);
        o += 3;
    }
    out[o] = '\0';
    return o;
}

// Letni cas EU: od posledni nedele v breznu do posledni nedele v rijnu, 01:00 UTC.
static bool is_summer(const struct tm *u)
{
    if (u->tm_mon != 2 && u->tm_mon != 9) {
        return u->tm_mon > 2 && u->tm_mon < 9;
    }
    int sunday = u->tm_mday - u->tm_wday;               // posledni nedele do dneska
    bool after = sunday + 7 > 31 &&                     // je to posledni v mesici
                 (u->tm_wday != 0 || u->tm_hour >= 1);
    return (u->tm_mon == 2) == after;
}

void rec_date(time_t utc, char *out, size_t cap)
{
    struct tm u;
    if (cap > 0) {
        out[0] = '\0';
    }
    if (utc == 0 || gmtime_r(&utc, &u) == NULL) {
        return;
    }
    time_t local = utc + (is_summer(&u) ? 7200 : 3600);
    if (gmtime_r(&local, &u) != NULL) {
        snprintf(out, cap, "%02d.%02d.%04d %02d:%02d", u.tm_mday % 100, (u.tm_mon + 1) % 100,
                 (u.tm_year + 1900) % 10000, u.tm_hour % 100, u.tm_min % 100);
    }
}

void rec_duration(uint32_t wav_size, char *out, size_t cap)
{
    unsigned s = wav_size > 44 ? (unsigned)((wav_size - 44) / 32000) : 0;
    if (s >= 3600) {
        snprintf(out, cap, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    } else {
        snprintf(out, cap, "%u:%02u", s / 60, s % 60);
    }
}

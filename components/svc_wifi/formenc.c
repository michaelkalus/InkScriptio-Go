#include "formenc.h"

#include <stdbool.h>
#include <string.h>

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Dekoduje [p, p+len) do out. Vraci delku nebo FORM_BAD.
static int decode(const char *p, size_t len, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        char c = p[i];
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (len - i < 3) {   // za '%' musi byt dve hex cislice
                return FORM_BAD;
            }
            int hi = hexv(p[i + 1]);
            int lo = hexv(p[i + 2]);
            if (hi < 0 || lo < 0) {
                return FORM_BAD;
            }
            c = (char)((hi << 4) | lo);
            i += 2;
        }
        if (c == '\0' || c == '\r' || c == '\n') {
            return FORM_BAD;
        }
        if (o + 1 >= cap) {
            return FORM_BAD;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return (int)o;
}

int form_field(const char *body, size_t len, const char *name, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return FORM_BAD;
    }
    out[0] = '\0';
    if (body == NULL || name == NULL || name[0] == '\0') {
        return FORM_BAD;
    }
    size_t nl = strlen(name);
    int result = FORM_MISSING;
    size_t pos = 0;
    while (pos <= len) {
        const char *amp = (pos < len) ? memchr(body + pos, '&', len - pos) : NULL;
        size_t plen = (amp != NULL) ? (size_t)(amp - (body + pos)) : len - pos;
        const char *pair = body + pos;
        // jmeno pole se porovnava nedekodovane (nase jmena jsou ciste ASCII)
        if (plen > nl && memcmp(pair, name, nl) == 0 && pair[nl] == '=') {
            if (result != FORM_MISSING) {
                out[0] = '\0';
                return FORM_BAD;   // duplicitni pole
            }
            result = decode(pair + nl + 1, plen - nl - 1, out, cap);
            if (result < 0) {
                out[0] = '\0';
                return FORM_BAD;
            }
        } else if (plen == nl && memcmp(pair, name, nl) == 0) {
            // "name" bez '=' -> prazdna hodnota
            if (result != FORM_MISSING) {
                out[0] = '\0';
                return FORM_BAD;
            }
            result = 0;
        }
        if (amp == NULL) {
            break;
        }
        pos += plen + 1;
    }
    return result;
}

bool form_valid(const char *body, size_t len)
{
    if (body == NULL) {
        return len == 0;
    }
    size_t pos = 0;
    while (pos < len) {
        const char *amp = memchr(body + pos, '&', len - pos);
        size_t plen = (amp != NULL) ? (size_t)(amp - (body + pos)) : len - pos;
        const char *pair = body + pos;
        const char *eq = memchr(pair, '=', plen);
        size_t nl = (eq != NULL) ? (size_t)(eq - pair) : plen;
        if (nl == 0) {
            return false;   // prazdne jmeno / prazdny par
        }
        for (size_t i = 0; i < nl; i++) {
            char c = pair[i];
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_';
            if (!ok) {
                return false;   // i %xx ve jmene: zakodovane jmeno by obeslo shodu
            }
        }
        for (size_t i = nl + 1; i < plen; i++) {
            if (pair[i] == '%') {
                if (plen - i < 3 || hexv(pair[i + 1]) < 0 || hexv(pair[i + 2]) < 0) {
                    return false;
                }
                i += 2;
            }
        }
        pos += plen + 1;
    }
    return true;
}

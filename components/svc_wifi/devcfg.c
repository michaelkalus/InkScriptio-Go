#include "devcfg.h"

#include <string.h>

static bool key_ok(const char *key)
{
    if (key == NULL || key[0] == '\0') {
        return false;
    }
    return strpbrk(key, "=\r\n") == NULL;
}

// Radek [p, p+len) (bez konce radku) zacina "key="?
static bool line_has_key(const char *p, size_t len, const char *key, size_t kl)
{
    return len > kl && memcmp(p, key, kl) == 0 && p[kl] == '=';
}

// Delka radku od p bez konce radku; *eol = delka konce radku (0 / 1 "\n" / 2 "\r\n").
static size_t line_len(const char *p, size_t rest, size_t *eol)
{
    const char *nl = memchr(p, '\n', rest);
    if (nl == NULL) {
        *eol = 0;
        return rest;
    }
    size_t len = (size_t)(nl - p);
    if (len > 0 && p[len - 1] == '\r') {
        *eol = 2;
        return len - 1;
    }
    *eol = 1;
    return len;
}

bool devcfg_get(const char *in, size_t in_len, const char *key, char *val, size_t cap)
{
    if (!key_ok(key) || val == NULL || cap == 0 || (in == NULL && in_len != 0)) {
        return false;
    }
    size_t kl = strlen(key);
    bool found = false;
    size_t pos = 0;
    while (pos < in_len) {
        size_t eol;
        size_t len = line_len(in + pos, in_len - pos, &eol);
        if (line_has_key(in + pos, len, key, kl)) {
            size_t vl = len - kl - 1;
            if (vl >= cap) {
                return false;
            }
            memcpy(val, in + pos + kl + 1, vl);
            val[vl] = '\0';
            found = true;
        }
        pos += len + eol;
    }
    return found;
}

typedef struct {
    char *out;
    size_t cap;
    size_t n;
    bool ok;
} outbuf_t;

static void put(outbuf_t *o, const char *p, size_t len)
{
    if (!o->ok || o->n + len >= o->cap) {   // misto i na NUL
        o->ok = false;
        return;
    }
    memcpy(o->out + o->n, p, len);
    o->n += len;
}

int devcfg_set(const char *in, size_t in_len, const char *key, const char *value,
               char *out, size_t cap)
{
    if (!key_ok(key) || value == NULL || out == NULL || cap == 0 ||
        (in == NULL && in_len != 0) || strpbrk(value, "\r\n") != NULL ||
        (in_len != 0 && memchr(in, '\0', in_len) != NULL)) {
        return -1;
    }
    size_t kl = strlen(key);
    size_t vl = strlen(value);
    outbuf_t o = { .out = out, .cap = cap, .n = 0, .ok = true };
    bool found = false;
    bool crlf = false;
    size_t last_eol = 1;   // prazdny vstup = neni co doplnovat
    size_t pos = 0;
    while (pos < in_len) {
        size_t eol;
        size_t len = line_len(in + pos, in_len - pos, &eol);
        if (eol == 2) {
            crlf = true;
        }
        if (line_has_key(in + pos, len, key, kl)) {
            put(&o, key, kl);
            put(&o, "=", 1);
            put(&o, value, vl);
            found = true;
        } else {
            put(&o, in + pos, len);
        }
        put(&o, in + pos + len, eol);
        last_eol = eol;
        pos += len + eol;
    }
    if (!found) {
        const char *nl = crlf ? "\r\n" : "\n";
        size_t nll = crlf ? 2 : 1;
        if (last_eol == 0) {
            put(&o, nl, nll);
        }
        put(&o, key, kl);
        put(&o, "=", 1);
        put(&o, value, vl);
        put(&o, nl, nll);
    }
    if (!o.ok) {
        out[0] = '\0';
        return -1;
    }
    out[o.n] = '\0';
    return (int)o.n;
}

bool devcfg_valid_pass(const char *s)
{
    if (s == NULL) {
        return false;
    }
    size_t l = strlen(s);
    if (l < 8 || l > DEVCFG_PASS_MAX) {
        return false;
    }
    for (size_t i = 0; i < l; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x21 || c > 0x7E) {
            return false;
        }
    }
    return true;
}

bool devcfg_valid_orientation(const char *s)
{
    return s != NULL && (strcmp(s, "left") == 0 || strcmp(s, "right") == 0);
}

bool devcfg_valid_onoff(const char *s)
{
    return s != NULL && (strcmp(s, "on") == 0 || strcmp(s, "off") == 0);
}

bool devcfg_valid_gain(const char *s)
{
    return devcfg_gain_tenths(s) >= 0;
}

int devcfg_gain_tenths(const char *s)
{
    if (s == NULL) {
        return -1;
    }
    // 1-2 cislice, volitelne '.' + 1 cislice; hodnota v desetinach 0..420
    int i = 0;
    int whole = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 2) {
        whole = whole * 10 + (s[i] - '0');
        i++;
    }
    if (i == 0) {
        return -1;
    }
    int tenth = 0;
    if (s[i] == '.') {
        if (s[i + 1] < '0' || s[i + 1] > '9') {
            return -1;
        }
        tenth = s[i + 1] - '0';
        i += 2;
    }
    if (s[i] != '\0') {
        return -1;
    }
    int t = whole * 10 + tenth;
    return (t <= 420) ? t : -1;
}

bool devcfg_editable(const char *in, size_t in_len)
{
    if (in == NULL) {
        return in_len == 0;
    }
    if (memchr(in, '\0', in_len) != NULL) {
        return false;
    }
    if (in_len >= 3 && memcmp(in, "\xEF\xBB\xBF", 3) == 0) {
        return false;   // BOM: ctecky pri bootu by prvni klic nevidely
    }
    size_t pos = 0;
    while (pos < in_len) {
        size_t eol;
        size_t len = line_len(in + pos, in_len - pos, &eol);
        if (len > DEVCFG_LINE_MAX) {
            return false;
        }
        // CR uprostred radku: ctecky pri bootu by hodnotu uriznuly driv nez editor
        if (memchr(in + pos, '\r', len) != NULL) {
            return false;
        }
        pos += len + eol;
    }
    return true;
}

void devcfg_web_begin(devcfg_web_t *w)
{
    memset(w, 0, sizeof(*w));
}

static void web_line(devcfg_web_t *w)
{
    size_t len = w->len;
    bool is_pass = len >= 9 && memcmp(w->line, "web_pass=", 9) == 0;
    if (w->overflow) {
        if (is_pass) {
            w->has_pass = false;
            w->pass[0] = '\0';
        }
    } else {
        if (len > 0 && w->line[len - 1] == '\r') {
            len--;   // CRLF
        }
        if (len >= 11 && memcmp(w->line, "web_portal=", 11) == 0) {
            w->portal_off = (len == 14 && memcmp(w->line + 11, "off", 3) == 0);
        } else if (is_pass) {
            const char *v = w->line + 9;
            size_t vl = len - 9;
            bool ok = vl >= 1 && vl <= DEVCFG_PASS_MAX;
            for (size_t i = 0; ok && i < vl; i++) {
                unsigned char c = (unsigned char)v[i];
                if (c < 0x20 || c == 0x7F) {
                    ok = false;
                }
            }
            w->has_pass = ok;
            if (ok) {
                memcpy(w->pass, v, vl);
            }
            w->pass[ok ? vl : 0] = '\0';
        }
    }
    w->len = 0;
    w->overflow = false;
}

void devcfg_web_feed(devcfg_web_t *w, const char *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (data[i] == '\n') {
            web_line(w);
        } else if (w->len < sizeof(w->line)) {
            w->line[w->len++] = data[i];
        } else {
            w->overflow = true;   // zacatek radku (klic) zustava v line
        }
    }
}

void devcfg_web_end(devcfg_web_t *w)
{
    if (w->len > 0 || w->overflow) {
        web_line(w);
    }
}

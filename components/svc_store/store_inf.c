#include "store_inf.h"

#include <string.h>

// Jeden radek bez konce (\n, \r\n).
typedef struct {
    const char *s;
    size_t len;
    size_t key_len;   // 0 = neni platne "klic=..."
} line_t;

static bool printable(const char *s, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (s[i] < 0x20 || s[i] > 0x7e) {
            return false;
        }
    }
    return true;
}

static bool key_valid(const char *key, size_t len)
{
    if (len == 0 || len > STORE_INF_KEY_MAX) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        char c = key[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

// Dalsi radek od *pos. false = konec obsahu.
static bool next_line(const char *buf, size_t len, size_t *pos, line_t *l)
{
    if (*pos >= len) {
        return false;
    }
    const char *s = buf + *pos;
    const char *nl = memchr(s, '\n', len - *pos);
    size_t n = (nl != NULL) ? (size_t)(nl - s) : len - *pos;
    *pos += n + (nl != NULL ? 1 : 0);
    if (nl != NULL && n > 0 && s[n - 1] == '\r') {
        n--;
    }
    l->s = s;
    l->len = n;
    const char *eq = memchr(s, '=', n);
    size_t kl = (eq != NULL) ? (size_t)(eq - s) : 0;
    l->key_len = key_valid(s, kl) ? kl : 0;
    return true;
}

static bool key_is(const line_t *l, const char *key, size_t key_len)
{
    return l->key_len == key_len && memcmp(l->s, key, key_len) == 0;
}

store_inf_status_t store_inf_check(const char *buf, size_t len)
{
    if (buf == NULL || len > STORE_INF_MAX) {
        return STORE_INF_BAD;
    }
    int versions = 0;
    size_t pos = 0;
    line_t l;
    while (next_line(buf, len, &pos, &l)) {
        if (l.len == 0) {
            continue;
        }
        if (l.key_len == 0 || !printable(l.s, l.len)) {
            return STORE_INF_BAD;
        }
        if (key_is(&l, "v", 1)) {
            if (l.len != 3 || l.s[2] != '1') {
                return STORE_INF_BAD;
            }
            versions++;
        }
    }
    return (versions == 1) ? STORE_INF_OK : STORE_INF_BAD;
}

bool store_inf_has(const char *buf, size_t len, const char *key)
{
    size_t key_len = strlen(key);
    size_t pos = 0;
    line_t l;
    while (key_len > 0 && next_line(buf, len, &pos, &l)) {
        if (key_is(&l, key, key_len)) {
            return true;
        }
    }
    return false;
}

bool store_inf_get(const char *buf, size_t len, const char *key, char *out, size_t cap)
{
    const char *val = NULL;
    size_t val_len = 0;
    size_t key_len = strlen(key);
    size_t pos = 0;
    line_t l;
    while (key_len > 0 && next_line(buf, len, &pos, &l)) {
        if (key_is(&l, key, key_len)) {
            val = l.s + key_len + 1;
            val_len = l.len - key_len - 1;
        }
    }
    if (val == NULL || val_len >= cap) {
        return false;
    }
    memcpy(out, val, val_len);
    out[val_len] = '\0';
    return true;
}

// Rozpracovany novy obsah; pri preteceni se jen zapamatuje chyba.
typedef struct {
    char buf[STORE_INF_MAX];
    size_t len;
    bool overflow;
} out_t;

static void put(out_t *o, const char *s, size_t n)
{
    if (o->overflow || n > sizeof(o->buf) - o->len) {
        o->overflow = true;
        return;
    }
    memcpy(o->buf + o->len, s, n);
    o->len += n;
}

static void put_pair(out_t *o, const char *key, const char *value)
{
    put(o, key, strlen(key));
    put(o, "=", 1);
    put(o, value, strlen(value));
    put(o, "\n", 1);
}

int store_inf_set(char *buf, size_t len, size_t cap, const char *key, const char *value)
{
    if (!key_valid(key, strlen(key)) || strcmp(key, "v") == 0 ||
        (value != NULL && !printable(value, strlen(value))) ||
        (len > 0 && store_inf_check(buf, len) != STORE_INF_OK)) {
        return -1;
    }
    out_t o = { .len = 0, .overflow = false };
    if (len == 0) {
        put_pair(&o, "v", "1");
    }
    bool done = (value == NULL);
    size_t key_len = strlen(key);
    size_t pos = 0;
    line_t l;
    while (next_line(buf, len, &pos, &l)) {
        if (l.len == 0) {
            continue;
        }
        if (!key_is(&l, key, key_len)) {
            put(&o, l.s, l.len);
            put(&o, "\n", 1);
        } else if (!done) {
            put_pair(&o, key, value);   // na misto prvniho vyskytu, dalsi se zahodi
            done = true;
        }
    }
    if (!done) {
        put_pair(&o, key, value);
    }
    if (o.overflow || o.len >= cap) {
        return -1;
    }
    memcpy(buf, o.buf, o.len);
    buf[o.len] = '\0';
    return (int)o.len;
}

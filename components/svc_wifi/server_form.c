#include "server_form.h"

#include <stdlib.h>
#include <string.h>

#include "devcfg.h"

#define K_PROVIDER "provider"
#define K_URL      "url"
#define K_TOKEN    "token"
#define K_HTTP     "allow_insecure_http"

bool server_form_editable(const char *in, size_t len)
{
    if (in == NULL || len == 0) {
        return len == 0;
    }
    if (memchr(in, '\0', len) != NULL ||
        (len >= 3 && memcmp(in, "\xEF\xBB\xBF", 3) == 0)) {
        return false;
    }
    size_t pos = 0;
    while (pos < len) {
        const char *nl = memchr(in + pos, '\n', len - pos);
        size_t n = (nl != NULL) ? (size_t)(nl - (in + pos)) : len - pos;
        size_t next = pos + n + (nl != NULL ? 1 : 0);
        if (nl != NULL && n > 0 && in[pos + n - 1] == '\r') {
            n--;
        }
        if (n > SERVER_LINE_MAX || memchr(in + pos, '\r', n) != NULL) {
            return false;
        }
        pos = next;
    }
    return true;
}

static void strip_slashes(char *url)
{
    size_t n = strlen(url);
    while (n > 0 && url[n - 1] == '/') {
        url[--n] = '\0';
    }
}

static bool token_ok(const char *s)
{
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        if (c <= 0x20 || c >= 0x7F) {
            return false;
        }
    }
    return true;
}

// Prepis pres volatile, aby ho prekladac nevynechal (buffer obsahuje token).
static void wipe(char *p, size_t n)
{
    volatile char *v = p;
    while (n-- > 0) {
        *v++ = '\0';
    }
}

server_form_res_t server_form_apply(const char *in, size_t len, const server_form_t *f,
                                    char *out, size_t cap, size_t *out_len)
{
    if (!server_form_editable(in, len)) {
        return SERVER_FORM_NOT_EDITABLE;
    }
    const bool openai = (f->kind == PROVIDER_KIND_OPENAI);
    const bool http = openai && f->allow_http;
    char url[SERVER_URL_MAX + 1];
    strcpy(url, f->url);   // stejna velikost
    strip_slashes(url);
    if (!provider_url_valid(url, http)) {
        return SERVER_FORM_BAD_URL;
    }
    if (!token_ok(f->token)) {
        return SERVER_FORM_BAD_TOKEN;
    }

    // Co plati ted (chybejici provider = inkscriptio, chybejici http = no).
    char v[SERVER_LINE_MAX + 1];
    provider_kind_t kind = PROVIDER_KIND_INKSCRIPTIO;
    const bool has_provider = devcfg_get(in, len, K_PROVIDER, v, sizeof(v));
    bool same_kind = !has_provider || provider_kind_parse(v, &kind);
    same_kind = same_kind && kind == f->kind;
    bool same_url = devcfg_get(in, len, K_URL, v, sizeof(v));
    if (same_url) {
        strip_slashes(v);
        same_url = strcmp(v, url) == 0;
    }
    bool old_http = false;
    bool same_http = !devcfg_get(in, len, K_HTTP, v, sizeof(v)) ||
                     provider_yesno_parse(v, &old_http);
    same_http = same_http && old_http == http;
    if (!devcfg_get(in, len, K_TOKEN, v, sizeof(v))) {
        v[0] = '\0';
    }
    const bool have_token = v[0] != '\0';
    const bool same_target = same_kind && same_url;
    const bool keep = f->token[0] == '\0' && same_target;
    const bool same_token = keep || strcmp(v, f->token) == 0;
    wipe(v, sizeof(v));
    if (!openai && f->token[0] == '\0' && !(keep && have_token)) {
        return SERVER_FORM_NEED_TOKEN;
    }

    // Kdyz se soubor stejne meni, zapis sluzbu vyslovne (ne jen vychozi).
    const bool write_kind = !same_kind ||
                            (!has_provider && !(same_url && same_token && same_http));
    const struct { const char *key; const char *val; bool same; } ch[] = {
        { K_PROVIDER, openai ? "openai" : "inkscriptio", !write_kind },
        { K_URL, url, same_url },
        { K_TOKEN, f->token, same_token },
        { K_HTTP, http ? "yes" : "no", same_http },
    };
    char *tmp = malloc(cap);
    if (tmp == NULL) {
        return SERVER_FORM_NO_MEM;
    }
    server_form_res_t res = SERVER_FORM_NO_CHANGE;
    const char *src = in;
    char *dst = out;
    for (size_t i = 0; i < sizeof(ch) / sizeof(ch[0]); i++) {
        if (ch[i].same) {
            continue;
        }
        int n = devcfg_set(src, len, ch[i].key, ch[i].val, dst, cap);
        if (n < 0) {
            res = SERVER_FORM_TOO_LONG;
            break;
        }
        res = SERVER_FORM_OK;
        len = (size_t)n;
        src = dst;
        dst = (dst == out) ? tmp : out;
    }
    if (res == SERVER_FORM_OK) {
        if (src == tmp) {
            memcpy(out, tmp, len + 1);
        }
        *out_len = len;
    }
    wipe(tmp, cap);
    free(tmp);
    return res;
}

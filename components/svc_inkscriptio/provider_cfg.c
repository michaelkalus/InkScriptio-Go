#include "provider_cfg.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

bool provider_kind_parse(const char *s, provider_kind_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    if (s[0] == '\0' || strcmp(s, "inkscriptio") == 0) {
        *out = PROVIDER_KIND_INKSCRIPTIO;
        return true;
    }
    if (strcmp(s, "openai") == 0) {
        *out = PROVIDER_KIND_OPENAI;
        return true;
    }
    return false;
}

static bool charset_ok(const char *s, size_t max, const char *extra)
{
    if (s == NULL) {
        return false;
    }
    size_t l = strlen(s);
    if (l == 0 || l > max) {
        return false;
    }
    for (size_t i = 0; i < l; i++) {
        char c = s[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  (strchr(extra, c) != NULL);
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool provider_model_valid(const char *s)
{
    return charset_ok(s, PROVIDER_MODEL_MAX, "._:/-");
}

bool provider_timeout_parse(const char *s, int *out)
{
    if (s == NULL || out == NULL || s[0] == '\0') {
        return false;
    }
    int v = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9' || i >= 5) {
            return false;
        }
        v = v * 10 + (s[i] - '0');
    }
    if (v < PROVIDER_TIMEOUT_MIN || v > PROVIDER_TIMEOUT_MAX) {
        return false;
    }
    *out = v;
    return true;
}

bool provider_yesno_parse(const char *s, bool *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    if (strcmp(s, "yes") == 0) {
        *out = true;
        return true;
    }
    if (strcmp(s, "no") == 0) {
        *out = false;
        return true;
    }
    return false;
}

// Delka schematu ("http://" / "https://") nebo 0.
static size_t scheme_len(const char *url, bool *is_http)
{
    if (strncmp(url, "https://", 8) == 0) {
        *is_http = false;
        return 8;
    }
    if (strncmp(url, "http://", 7) == 0) {
        *is_http = true;
        return 7;
    }
    return 0;
}

bool provider_url_valid(const char *url, bool allow_http)
{
    if (url == NULL) {
        return false;
    }
    bool is_http = false;
    size_t sl = scheme_len(url, &is_http);
    if (sl == 0 || (is_http && !allow_http)) {
        return false;
    }
    const char *host = url + sl;
    if (host[0] == '\0' || host[0] == '/' || host[0] == ':') {
        return false;
    }
    for (const char *p = url; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c >= 0x7F || c == '@' || c == '#' || c == '?' || c == '"' ||
            c == '\\') {
            return false;
        }
    }
    return true;
}

const char *provider_default_model(const char *url)
{
    static const char host[] = "api.openai.com";
    const size_t hl = sizeof(host) - 1;
    if (url != NULL) {
        bool is_http = false;
        const char *h = url + scheme_len(url, &is_http);
        if (strncasecmp(h, host, hl) == 0 &&
            (h[hl] == '\0' || h[hl] == '/' || h[hl] == ':')) {
            return "gpt-transcribe";
        }
    }
    return "whisper-1";
}

// gpt-transcribe and its dated versions take a list of languages.
static bool model_takes_languages(const char *model)
{
    static const char name[] = "gpt-transcribe";
    const size_t l = sizeof(name) - 1;
    return strncmp(model, name, l) == 0 && (model[l] == '\0' || model[l] == '-');
}

int provider_endpoint(const char *url, char *out, size_t cap)
{
    if (out == NULL || cap == 0 || !provider_url_valid(url, true)) {
        return -1;
    }
    bool is_http = false;
    size_t sl = scheme_len(url, &is_http);
    size_t l = strlen(url);
    while (l > sl && url[l - 1] == '/') {   // koncova lomitka pryc
        l--;
    }
    bool has_path = memchr(url + sl, '/', l - sl) != NULL;
    int n = snprintf(out, cap, "%.*s%s", (int)l, url, has_path ? "" : "/v1/audio/transcriptions");
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

int provider_multipart_head(const char *boundary, const char *model, const char *language,
                            char *out, size_t cap)
{
    if (out == NULL || cap == 0 || !provider_model_valid(model) ||
        !charset_ok(boundary, 70, "-") || language == NULL ||
        (language[0] != '\0' && !charset_ok(language, 7, "-"))) {
        return -1;
    }
    int n = snprintf(out, cap,
        "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n", boundary, model);
    if (n > 0 && (size_t)n < cap && language[0] != '\0') {
        n += snprintf(out + n, cap - (size_t)n,
            "--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n",
            boundary, model_takes_languages(model) ? "languages[]" : "language", language);
    }
    if (n > 0 && (size_t)n < cap) {
        n += snprintf(out + n, cap - (size_t)n,
            "--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n"
            "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"recording.wav\"\r\n"
            "Content-Type: audio/wav\r\n\r\n", boundary, boundary);
    }
    if (n <= 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

void provider_device_name(char *name, size_t cap, const uint8_t mac[6])
{
    if (name[strspn(name, " \t")] == '\0') {
        snprintf(name, cap, "go-%02x%02x", mac[4], mac[5]);
    }
}

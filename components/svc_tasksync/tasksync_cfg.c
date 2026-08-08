#include "tasksync_cfg.h"
#include "fnv1a.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Strop delky jednoho radku vstupu (vc. \0). Delsi radek = chyba.
#define LINE_MAX_LEN 256

static void set_err(char *err, size_t errlen, const char *msg)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s", msg);
    }
}

// Trim vodicich/koncovych whitespace na miste; vraci ukazatel na prvni
// nebilely znak (uvnitr stejneho bufferu, ktery byl take zkraceny na konci).
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
    return s;
}

// Bezpecny strlcpy nahradou (BSD strlcpy neni vsude dostupne v hostovem
// prostredi za striktniho -std=c11); vzdy null-terminuje dst.
static void safe_strcpy(char *dst, size_t dstlen, const char *src)
{
    if (dstlen == 0) {
        return;
    }
    size_t n = strlen(src);
    if (n >= dstlen) {
        n = dstlen - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

// Naparsuje cely token jako int (zadne zbytkove znaky). Vraci 0 pri uspechu.
static int parse_int(const char *tok, int *out)
{
    if (tok == NULL || *tok == '\0') {
        return -1;
    }
    char *endptr = NULL;
    long v = strtol(tok, &endptr, 10);
    if (endptr == tok || *endptr != '\0') {
        return -1;
    }
    *out = (int)v;
    return 0;
}

int tasksync_cfg_parse(const char *text, tasksync_cfg_t *out, char *err, size_t errlen)
{
    if (out == NULL) {
        set_err(err, errlen, "out je NULL");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    if (text == NULL) {
        set_err(err, errlen, "text je NULL");
        return -1;
    }

    int have_project_id = 0;

    const char *p = text;
    while (*p != '\0') {
        // Vytahni jeden radek do lokalniho bufferu (bez '\n').
        char line[LINE_MAX_LEN];
        size_t len = 0;
        while (*p != '\0' && *p != '\n') {
            if (len + 1 >= sizeof(line)) {
                set_err(err, errlen, "radek prekracuje maximalni delku");
                return -1;
            }
            line[len++] = *p++;
        }
        line[len] = '\0';
        if (*p == '\n') {
            ++p;
        }
        // Strip osamocene '\r' (CRLF).
        if (len > 0 && line[len - 1] == '\r') {
            line[--len] = '\0';
        }

        char *trimmed = trim(line);
        if (trimmed[0] == '\0' || trimmed[0] == '#') {
            continue;
        }

        char *eq = strchr(trimmed, '=');
        if (eq == NULL) {
            continue;   // radek bez '=' - ignoruj (ne fatalni)
        }
        *eq = '\0';
        char *key = trim(trimmed);
        char *val = trim(eq + 1);

        if (strcmp(key, "provider") == 0) {
            safe_strcpy(out->provider, sizeof(out->provider), val);
        } else if (strcmp(key, "url") == 0) {
            safe_strcpy(out->url, sizeof(out->url), val);
        } else if (strcmp(key, "api_key") == 0) {
            safe_strcpy(out->api_key, sizeof(out->api_key), val);
        } else if (strcmp(key, "project_id") == 0) {
            int v;
            if (parse_int(val, &v) != 0) {
                set_err(err, errlen, "project_id neni cele cislo");
                return -1;
            }
            if (v <= 0) {
                set_err(err, errlen, "project_id musi byt kladne");
                return -1;
            }
            out->project_id = v;
            have_project_id = 1;
        } else if (strcmp(key, "tracker_id") == 0) {
            int v;
            if (parse_int(val, &v) != 0) {
                set_err(err, errlen, "tracker_id neni cele cislo");
                return -1;
            }
            if (v < 0) {
                set_err(err, errlen, "tracker_id nesmi byt zaporne");
                return -1;
            }
            out->tracker_id = v;
        } else if (strcmp(key, "custom_field_id") == 0) {
            int v;
            if (parse_int(val, &v) != 0) {
                set_err(err, errlen, "custom_field_id neni cele cislo");
                return -1;
            }
            if (v < 0) {
                set_err(err, errlen, "custom_field_id nesmi byt zaporne");
                return -1;
            }
            out->custom_field_id = v;
        } else if (strcmp(key, "sync") == 0) {
            if (strcmp(val, "auto") == 0) {
                out->sync_auto = 1;
            } else if (strcmp(val, "manual") == 0) {
                out->sync_auto = 0;
            } else {
                set_err(err, errlen, "sync musi byt auto nebo manual");
                return -1;
            }
        }
        // nezname klice ignoruj
    }

    if (out->url[0] != '\0' && strncmp(out->url, "https://", 8) != 0) {
        set_err(err, errlen, "url musi zacinat https://");
        return -1;
    }
    if (out->provider[0] == '\0') {
        set_err(err, errlen, "chybi provider");
        return -1;
    }
    if (out->url[0] == '\0') {
        set_err(err, errlen, "chybi url");
        return -1;
    }
    if (out->api_key[0] == '\0') {
        set_err(err, errlen, "chybi api_key");
        return -1;
    }
    if (!have_project_id) {
        set_err(err, errlen, "chybi project_id");
        return -1;
    }

    out->valid = 1;
    return 0;
}

uint32_t tasksync_cfg_fp(const tasksync_cfg_t *c)
{
    char buf[400];
    snprintf(buf, sizeof(buf), "%s|%s|%s|%d|%d|%d|%d",
              c->provider, c->url, c->api_key, c->project_id,
              c->tracker_id, c->custom_field_id, c->sync_auto);
    return fsutil_fnv1a_str(buf);
}

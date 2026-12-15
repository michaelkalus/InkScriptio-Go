#include "resp_field.h"
#include <string.h>

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    return p;
}

// p ukazuje za uvodni uvozovku. Vraci ukazatel na koncovou uvozovku, nebo NULL
// kdyz string v bufferu nekonci nebo obsahuje syrovy ridici znak (neplatny JSON;
// novy radek v job_id by rozbil radkovy format .job).
static const char *string_end(const char *p)
{
    while (*p != '"') {
        if (*p == '\\') {
            p++;
        }
        if ((unsigned char)*p < 0x20) {   // vc. NUL
            return NULL;
        }
        p++;
    }
    return p;
}

// Preskoci hodnotu libovolneho typu. NULL = useknuta.
static const char *skip_value(const char *p)
{
    int depth = 0;
    for (; *p != '\0'; p++) {
        if (*p == '"') {
            p = string_end(p + 1);
            if (p == NULL) {
                return NULL;
            }
            if (depth == 0) {
                return p + 1;
            }
        } else if (*p == '{' || *p == '[') {
            depth++;
        } else if (*p == '}' || *p == ']') {
            if (depth == 0) {
                return p;       // konec top-level objektu za cislem/literalem
            }
            if (--depth == 0) {
                return p + 1;
            }
        } else if (*p == ',' && depth == 0) {
            return p;
        }
    }
    return NULL;
}

bool resp_top_string(const char *buf, const char *key, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (buf == NULL || key == NULL) {
        return false;
    }
    size_t want = strlen(key);
    const char *p = skip_ws(buf);
    if (*p != '{') {
        return false;
    }
    p = skip_ws(p + 1);
    while (*p == '"') {
        const char *k = p + 1;
        const char *ke = string_end(k);
        if (ke == NULL) {
            return false;
        }
        p = skip_ws(ke + 1);
        if (*p != ':') {
            return false;
        }
        p = skip_ws(p + 1);
        if ((size_t)(ke - k) == want && memcmp(k, key, want) == 0) {
            if (*p != '"') {
                return false;
            }
            const char *v = p + 1;
            const char *ve = string_end(v);
            if (ve == NULL) {
                return false;
            }
            size_t n = (size_t)(ve - v);
            if (n >= cap || memchr(v, '\\', n) != NULL) {
                return false;
            }
            memcpy(out, v, n);
            out[n] = '\0';
            return true;
        }
        p = skip_value(p);
        if (p == NULL) {
            return false;
        }
        p = skip_ws(p);
        if (*p != ',') {
            return false;
        }
        p = skip_ws(p + 1);
    }
    return false;
}

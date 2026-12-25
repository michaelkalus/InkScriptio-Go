#include "types_form.h"
#include "fnv1a.h"
#include "formenc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

uint32_t types_rev(const types_cfg_t *c)
{
    char txt[TYPES_TXT_MAX + 1];
    return types_format(c, txt, sizeof(txt)) < 0 ? 0 : fsutil_fnv1a_str(txt);
}

static int row_field(const char *body, size_t len, const char *key, int row, char *out, size_t cap)
{
    char name[12];
    snprintf(name, sizeof(name), "%s%d", key, row);
    return form_field(body, len, name, out, cap);
}

static bool row_flag(const char *body, size_t len, const char *key, int row)
{
    char v[4];
    return row_field(body, len, key, row, v, sizeof(v)) > 0 && strcmp(v, "1") == 0;
}

// Phone keyboards like to add a space after a word.
static const char *trim(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && s[n - 1] == ' ') {
        s[--n] = '\0';
    }
    return s + strspn(s, " ");
}

types_form_res_t types_form_apply(const types_cfg_t *cur, const char *body, size_t len,
                                  types_cfg_t *out)
{
    char v[64];
    char *end;
    if (!form_valid(body, len) || form_field(body, len, "rev", v, sizeof(v)) <= 0) {
        return TYPES_FORM_BAD;
    }
    if (strtoul(v, &end, 16) != types_rev(cur) || *end != '\0') {
        return TYPES_FORM_STALE;
    }

    types_cfg_t c = { .next = cur->next, .first = cur->first };
    bool seen[TYPES_MAX] = { false };
    int seen_n = 0;
    for (int row = 0; row < TYPES_MAX; row++) {
        if (row_field(body, len, "id", row, v, sizeof(v)) <= 0 ||
            v[strspn(v, "0123456789")] != '\0' || strlen(v) > 5) {
            return TYPES_FORM_BAD;
        }
        unsigned long id = strtoul(v, NULL, 10);
        if (id != 0) {
            int at = (id <= TYPE_ID_MAX) ? types_find(cur, (uint16_t)id) : -1;
            if (at < 0 || seen[at]) {
                return TYPES_FORM_STALE;
            }
            seen[at] = true;
            seen_n++;
        }
        if (row_flag(body, len, "del", row)) {
            continue;
        }
        if (row_field(body, len, "name", row, v, sizeof(v)) < 0) {
            return TYPES_FORM_BAD_NAME;     // too long or not ASCII
        }
        const char *name = trim(v);
        if (id == 0 && name[0] == '\0') {
            continue;
        }
        if (!types_name_ok(name)) {
            return TYPES_FORM_BAD_NAME;
        }
        for (int i = 0; i < c.n; i++) {
            if (strcasecmp(c.t[i].name, name) == 0) {
                return TYPES_FORM_DUP_NAME;
            }
        }
        if (id == 0 && c.next >= TYPE_ID_MAX) {
            return TYPES_FORM_BAD;
        }
        rec_type_t *t = &c.t[c.n++];
        t->id = (id != 0) ? (uint16_t)id : c.next++;
        t->keep = row_flag(body, len, "keep", row);
        snprintf(t->name, sizeof(t->name), "%s", name);
    }
    if (seen_n != cur->n) {
        return TYPES_FORM_STALE;
    }
    if (c.n == 0) {
        return TYPES_FORM_EMPTY;
    }
    *out = c;
    return types_rev(&c) == types_rev(cur) ? TYPES_FORM_NO_CHANGE : TYPES_FORM_OK;
}

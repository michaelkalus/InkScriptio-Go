#include "types_cfg.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define LINE_MAX_LEN 63

void types_default(types_cfg_t *c, bool meeting_keep, bool todo_keep, uint16_t first)
{
    *c = (types_cfg_t){
        .t = { { .id = TYPE_ID_MEETING, .keep = meeting_keep, .name = "Meeting" },
               { .id = TYPE_ID_TODO, .keep = todo_keep, .name = "Todo" } },
        .n = 2,
        .next = TYPE_ID_TODO + 1,
        .first = first,
    };
}

bool types_name_ok(const char *name)
{
    size_t n = strlen(name);
    if (n == 0 || n > TYPE_NAME_MAX || name[0] == ' ' || name[n - 1] == ' ') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == ' ' || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

// Digits only up to `end`, at most `max`. NULL = not a number, else the position after it.
static const char *take_num(const char *s, char end, uint32_t max, uint32_t *out)
{
    uint32_t v = 0;
    const char *p = s;
    for (; *p >= '0' && *p <= '9'; p++) {
        v = v * 10 + (uint32_t)(*p - '0');
        if (v > max) {
            return NULL;
        }
    }
    if (p == s || *p != end) {
        return NULL;
    }
    *out = v;
    return (end == '\0') ? p : p + 1;
}

static bool add_type(types_cfg_t *c, const char *val)
{
    uint32_t id, keep;
    const char *p = take_num(val, ',', TYPE_ID_MAX, &id);
    p = (p != NULL) ? take_num(p, ',', 1, &keep) : NULL;
    if (p == NULL || id == 0 || c->n == TYPES_MAX || !types_name_ok(p)) {
        return false;
    }
    for (int i = 0; i < c->n; i++) {
        if (c->t[i].id == id || strcasecmp(c->t[i].name, p) == 0) {
            return false;
        }
    }
    rec_type_t *t = &c->t[c->n++];
    t->id = (uint16_t)id;
    t->keep = (keep == 1);
    snprintf(t->name, sizeof(t->name), "%s", p);
    if (c->next <= id) {
        c->next = (uint16_t)(id + 1);
    }
    return true;
}

static bool parse_line(types_cfg_t *c, const char *l, int *versions, int *firsts)
{
    uint32_t v;
    if (l[0] == '\0' || l[0] == '#') {
        return true;
    }
    if (strncmp(l, "v=", 2) == 0) {
        (*versions)++;
        return strcmp(l + 2, "1") == 0;
    }
    if (strncmp(l, "first=", 6) == 0) {
        (*firsts)++;
        if (take_num(l + 6, '\0', UINT16_MAX, &v) == NULL) {
            return false;
        }
        c->first = (uint16_t)v;
        return true;
    }
    if (strncmp(l, "next=", 5) == 0) {
        if (take_num(l + 5, '\0', UINT16_MAX, &v) == NULL) {
            return false;
        }
        if (v > c->next) {
            c->next = (uint16_t)v;
        }
        return true;
    }
    if (strncmp(l, "type=", 5) == 0) {
        return add_type(c, l + 5);
    }
    return strchr(l, '=') != NULL && (unsigned char)l[0] < 0x80;   // unknown key; a BOM is not one
}

bool types_parse(const char *in, size_t len, types_cfg_t *out)
{
    if (memchr(in, '\0', len) != NULL) {
        return false;
    }
    types_cfg_t c = { .next = 1 };
    int versions = 0, firsts = 0;
    for (size_t pos = 0; pos < len;) {
        const char *nl = memchr(in + pos, '\n', len - pos);
        size_t n = (nl != NULL) ? (size_t)(nl - in) - pos : len - pos;
        size_t next = pos + n + 1;
        if (n > 0 && in[pos + n - 1] == '\r') {
            n--;
        }
        char l[LINE_MAX_LEN + 1];
        if (n > LINE_MAX_LEN) {
            if (in[pos] != '#') {
                return false;
            }
            n = LINE_MAX_LEN;
        }
        memcpy(l, in + pos, n);
        l[n] = '\0';
        if (!parse_line(&c, l, &versions, &firsts)) {
            return false;
        }
        pos = next;
    }
    if (versions != 1 || firsts != 1 || c.n == 0) {
        return false;
    }
    *out = c;
    return true;
}

int types_format(const types_cfg_t *c, char *out, size_t cap)
{
    int n = snprintf(out, cap, "v=1\nnext=%u\nfirst=%u\n", c->next, c->first);
    for (int i = 0; i < c->n && n > 0 && (size_t)n < cap; i++) {
        int r = snprintf(out + n, cap - (size_t)n, "type=%u,%d,%s\n",
                         c->t[i].id, c->t[i].keep ? 1 : 0, c->t[i].name);
        n = (r > 0) ? n + r : -1;
    }
    return (n > 0 && (size_t)n < cap) ? n : -1;
}

int types_find(const types_cfg_t *c, uint16_t id)
{
    for (int i = 0; i < c->n; i++) {
        if (c->t[i].id == id) {
            return i;
        }
    }
    return -1;
}

uint16_t types_cycle(const types_cfg_t *c, uint16_t id)
{
    int i = types_find(c, id);
    return c->t[(i + 1) % c->n].id;     // unknown: -1 + 1 = the first one
}

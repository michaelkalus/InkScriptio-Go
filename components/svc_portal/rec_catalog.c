#include "rec_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PER_KIND (REC_CAT_TABLE / 2)

void rec_cat_begin(rec_cat_t *c)
{
    memset(c->it, 0, REC_CAT_TABLE * sizeof(c->it[0]));
    c->n = 0;
    c->more = false;
}

void rec_cat_add(rec_cat_t *c, store_id_t id, uint32_t time, uint32_t size, uint8_t flag)
{
    if (id.index < 0 || id.index >= PER_KIND || (unsigned)id.kind > 1) {
        return;
    }
    rec_item_t *it = &c->it[(int)id.kind * PER_KIND + id.index];
    // Zvuk ma prednost; prepis jen doplni, co chybi.
    if (flag == REC_F_WAV || !(it->flags & REC_F_WAV)) {
        it->size = size;
        it->time = (time != 0) ? time : it->time;
    } else if (it->time == 0) {
        it->time = time;
    }
    it->index = (uint16_t)id.index;
    it->kind = (uint8_t)id.kind;
    it->flags |= flag;
}

int rec_cmp(const rec_item_t *a, const rec_item_t *b)
{
    if (a->time != b->time) {
        return a->time > b->time ? -1 : 1;      // 0 = bez casu, vyjde nakonec
    }
    if (a->kind != b->kind) {
        return a->kind < b->kind ? -1 : 1;
    }
    return (int)b->index - (int)a->index;
}

static int cmp_qsort(const void *a, const void *b)
{
    return rec_cmp(a, b);
}

void rec_cat_finish(rec_cat_t *c)
{
    int n = 0;
    for (int i = 0; i < REC_CAT_TABLE; i++) {
        if (c->it[i].flags != 0) {
            c->it[n++] = c->it[i];
        }
    }
    qsort(c->it, (size_t)n, sizeof(c->it[0]), cmp_qsort);
    c->more = n > REC_CAT_MAX;
    c->n = c->more ? REC_CAT_MAX : n;
}

int rec_key_format(const rec_item_t *it, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%lu-%c%d", (unsigned long)it->time,
                     it->kind == STORE_KIND_TASK ? 't' : 'r', it->index);
    return (n > 0 && (size_t)n < cap) ? n : -1;
}

// Jen cislice, nejvys max. false = zadna cislice nebo pretekla.
static bool take_num(const char **s, uint32_t max, uint32_t *out)
{
    uint64_t v = 0;
    const char *p = *s;
    for (; *p >= '0' && *p <= '9'; p++) {
        v = v * 10 + (uint64_t)(*p - '0');
        if (v > max) {
            return false;
        }
    }
    if (p == *s) {
        return false;
    }
    *s = p;
    *out = (uint32_t)v;
    return true;
}

bool rec_key_parse(const char *s, rec_item_t *out)
{
    uint32_t t, i;
    if (!take_num(&s, UINT32_MAX, &t) || *s++ != '-') {
        return false;
    }
    char k = *s;
    if ((k != 'r' && k != 't') || (s++, !take_num(&s, PER_KIND - 1, &i)) || *s != '\0') {
        return false;
    }
    *out = (rec_item_t){ .time = t, .index = (uint16_t)i,
                         .kind = (k == 't') ? STORE_KIND_TASK : STORE_KIND_REC };
    return true;
}

void rec_cat_page(const rec_cat_t *c, rec_match_t match, void *ctx, rec_dir_t dir,
                  const rec_item_t *key, rec_page_t *out)
{
    memset(out, 0, sizeof(*out));
    int before = 0, upto = 0;       // kolik polozek je pred klicem / pred nim vcetne nej
    for (int i = 0; i < c->n; i++) {
        if (match != NULL && !match(&c->it[i], ctx)) {
            continue;
        }
        out->total++;
        if (dir != REC_FROM_START) {
            int r = rec_cmp(&c->it[i], key);
            before += (r < 0);
            upto += (r <= 0);
        }
    }
    int start = (dir == REC_OLDER) ? upto : (dir == REC_NEWER) ? before - REC_CAT_PAGE : 0;
    if (start >= out->total) {
        start = out->total - REC_CAT_PAGE;      // za koncem -> posledni stranka
    }
    if (start < 0) {
        start = 0;
    }
    int pos = 0;
    for (int i = 0; i < c->n && out->n < REC_CAT_PAGE; i++) {
        if (match != NULL && !match(&c->it[i], ctx)) {
            continue;
        }
        if (pos++ >= start) {
            out->idx[out->n++] = i;
        }
    }
    out->first = out->total > 0 ? start + 1 : 0;
    out->newer = start > 0;
    out->older = start + out->n < out->total;
}

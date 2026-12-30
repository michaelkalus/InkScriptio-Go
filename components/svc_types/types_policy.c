#include "types_policy.h"

#include <stdio.h>
#include <string.h>

// "17" -> 17, anything that is not a valid id -> 0
static uint16_t parse_id(const char *s)
{
    uint32_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        v = v * 10 + (uint32_t)(*s - '0');
        if (v > TYPE_ID_MAX) {
            return 0;
        }
    }
    return (*s == '\0') ? (uint16_t)v : 0;
}

bool types_is_legacy(const type_rec_t *r, uint16_t first)
{
    return r->type[0] == '\0' && r->tag[0] == '\0' && r->store[0] == '\0' &&
           (r->is_task || r->index < first);
}

upload_policy_t types_upload_policy(const type_rec_t *r, uint16_t first, bool legacy_keep)
{
    upload_policy_t p = { .tag = "", .keep = false };
    if (types_is_legacy(r, first)) {
        snprintf(p.tag, sizeof(p.tag), "%s", r->is_task ? "ukol" : "schuzka");
        p.keep = legacy_keep;
        return p;
    }
    if (types_name_ok(r->tag)) {
        snprintf(p.tag, sizeof(p.tag), "%s", r->tag);
        p.keep = parse_id(r->type) != 0 && strcmp(r->store, "1") == 0;
    }
    return p;
}

uint16_t types_rec_id(const type_rec_t *r, uint16_t first)
{
    if (types_is_legacy(r, first)) {
        return r->is_task ? TYPE_ID_TODO : TYPE_ID_MEETING;
    }
    return parse_id(r->type);
}

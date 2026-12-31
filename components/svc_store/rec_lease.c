#include "rec_lease.h"

#include <stddef.h>

static bool is_free(const rec_lease_slot_t *s)
{
    return s->shared == 0 && !s->excl;
}

static rec_lease_slot_t *find(const rec_lease_t *t, store_id_t id)
{
    for (int i = 0; i < REC_LEASE_SLOTS; i++) {
        const rec_lease_slot_t *s = &t->slot[i];
        if (!is_free(s) && s->id.kind == id.kind && s->id.index == id.index) {
            return (rec_lease_slot_t *)s;
        }
    }
    return NULL;
}

static rec_lease_slot_t *find_or_new(rec_lease_t *t, store_id_t id)
{
    rec_lease_slot_t *s = find(t, id);
    for (int i = 0; s == NULL && i < REC_LEASE_SLOTS; i++) {
        if (is_free(&t->slot[i])) {
            s = &t->slot[i];
            s->id = id;
        }
    }
    return s;
}

bool rec_lease_share(rec_lease_t *t, store_id_t id)
{
    rec_lease_slot_t *s = find_or_new(t, id);
    if (s == NULL || s->excl) {
        return false;
    }
    s->shared++;
    return true;
}

void rec_lease_unshare(rec_lease_t *t, store_id_t id)
{
    rec_lease_slot_t *s = find(t, id);
    if (s != NULL && s->shared > 0) {
        s->shared--;
    }
}

bool rec_lease_claim(rec_lease_t *t, store_id_t id)
{
    rec_lease_slot_t *s = find_or_new(t, id);
    if (s == NULL || s->excl) {
        return false;
    }
    s->excl = true;
    return true;
}

bool rec_lease_claim_ready(const rec_lease_t *t, store_id_t id)
{
    const rec_lease_slot_t *s = find(t, id);
    return s != NULL && s->excl && s->shared == 0;
}

void rec_lease_unclaim(rec_lease_t *t, store_id_t id)
{
    rec_lease_slot_t *s = find(t, id);
    if (s != NULL) {
        s->excl = false;
    }
}

bool rec_lease_wanted(const rec_lease_t *t, store_id_t id)
{
    const rec_lease_slot_t *s = find(t, id);
    return s != NULL && s->excl;
}

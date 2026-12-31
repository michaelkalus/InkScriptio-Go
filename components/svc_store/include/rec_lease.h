// rec_lease - rezervace nahravek (ciste jadro, zamek drzi volajici).
//
// Sdilena rezervace = nekdo soubory nahravky cte nebo na ni pracuje fronta.
// Vyhradni = nekdo ji maze: od naroku (claim) uz neprojde zadna nova sdilena a
// mazat se smi, az stare skonci (claim_ready).
#pragma once

#include <stdbool.h>
#include "store_name.h"

#ifdef __cplusplus
extern "C" {
#endif

#define REC_LEASE_SLOTS 8

typedef struct {
    store_id_t id;
    int  shared;
    bool excl;
} rec_lease_slot_t;     // volny slot: shared 0 a excl false

typedef struct {
    rec_lease_slot_t slot[REC_LEASE_SLOTS];
} rec_lease_t;

bool rec_lease_share(rec_lease_t *t, store_id_t id);     // false = nekdo maze, nebo plno
void rec_lease_unshare(rec_lease_t *t, store_id_t id);
bool rec_lease_claim(rec_lease_t *t, store_id_t id);     // false = uz maze jiny, nebo plno
bool rec_lease_claim_ready(const rec_lease_t *t, store_id_t id);   // true = ctenari odesli
void rec_lease_unclaim(rec_lease_t *t, store_id_t id);
bool rec_lease_wanted(const rec_lease_t *t, store_id_t id);   // true = somebody claimed it

#ifdef __cplusplus
}
#endif

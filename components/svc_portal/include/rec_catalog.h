// rec_catalog - seznam nahravek pro web portal: sloucit zvuk a prepis, seradit,
// strankovat (ciste C, host test). Pamet dodava volajici.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "store_name.h"

#define REC_CAT_MAX   2000      // tolik nejnovejsich zustane v seznamu
#define REC_CAT_PAGE  20
#define REC_CAT_TABLE 20000     // 2 druhy x 10000 cisel

#define REC_F_WAV 1
#define REC_F_TXT 2

typedef struct {
    uint32_t time;      // cas zvuku, jinak prepisu; 0 = neznamy
    uint32_t size;      // velikost zvuku, jinak prepisu
    uint16_t index;
    uint8_t  kind;      // store_kind_t
    uint8_t  flags;     // REC_F_*
} rec_item_t;

typedef struct {
    rec_item_t *it;     // REC_CAT_TABLE mist, po rec_cat_finish plati prvnich n
    int         n;
    bool        more;   // starsi se do REC_CAT_MAX nevesly
} rec_cat_t;

void rec_cat_begin(rec_cat_t *c);
// Prida soubor (flag REC_F_WAV nebo REC_F_TXT) v libovolnem poradi.
void rec_cat_add(rec_cat_t *c, store_id_t id, uint32_t time, uint32_t size, uint8_t flag);
void rec_cat_finish(rec_cat_t *c);

// Uplne usporadani: nejnovejsi prvni, bez casu nakonec, pak druh, pak cislo sestupne.
int  rec_cmp(const rec_item_t *a, const rec_item_t *b);

// Misto v seznamu do odkazu: "<cas>-r52" / "<cas>-t37". Plati, i kdyz nahravka
// mezitim zmizi. Format vraci delku, -1 kdyz se nevejde.
int  rec_key_format(const rec_item_t *it, char *out, size_t cap);
bool rec_key_parse(const char *s, rec_item_t *out);

typedef enum { REC_FROM_START, REC_OLDER, REC_NEWER } rec_dir_t;

typedef struct {
    int  idx[REC_CAT_PAGE];     // indexy do rec_cat_t.it
    int  n;
    int  first;                 // poradi prvni polozky od 1 (0 = prazdny seznam)
    int  total;
    bool newer, older;          // je kam listovat
} rec_page_t;

// Does the item belong to the list? NULL instead of a function = all items.
typedef bool (*rec_match_t)(const rec_item_t *it, void *ctx);

// key is read only for OLDER/NEWER.
void rec_cat_page(const rec_cat_t *c, rec_match_t match, void *ctx, rec_dir_t dir,
                  const rec_item_t *key, rec_page_t *out);

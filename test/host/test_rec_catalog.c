// Host test: rec_catalog (slouceni zvuku a prepisu, razeni, strankovani).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rec_catalog.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)
#define REC(i)  ((store_id_t){ STORE_KIND_REC, (i) })
#define TASK(i) ((store_id_t){ STORE_KIND_TASK, (i) })

static rec_item_t s_buf[REC_CAT_TABLE];
static rec_cat_t c = { .it = s_buf };

static void test_merge(void)
{
    for (int order = 0; order < 2; order++) {
        rec_cat_begin(&c);
        if (order == 0) {
            rec_cat_add(&c, REC(5), 100, 9000, REC_F_WAV);
        }
        rec_cat_add(&c, REC(5), 160, 40, REC_F_TXT);
        if (order == 1) {
            rec_cat_add(&c, REC(5), 100, 9000, REC_F_WAV);
        }
        rec_cat_add(&c, TASK(5), 170, 41, REC_F_TXT);
        rec_cat_finish(&c);
        CHECK(c.n == 2 && !c.more);
        CHECK(c.it[0].kind == STORE_KIND_TASK && c.it[0].index == 5 && c.it[0].time == 170 &&
              c.it[0].size == 41 && c.it[0].flags == REC_F_TXT);
        CHECK(c.it[1].kind == STORE_KIND_REC && c.it[1].time == 100 && c.it[1].size == 9000 &&
              c.it[1].flags == (REC_F_WAV | REC_F_TXT));
    }
    // zvuk bez casu: razeni prevezme cas prepisu, velikost zustane zvuku
    rec_cat_begin(&c);
    rec_cat_add(&c, REC(1), 0, 9000, REC_F_WAV);
    rec_cat_add(&c, REC(1), 160, 40, REC_F_TXT);
    rec_cat_add(&c, (store_id_t){ STORE_KIND_REC, 10000 }, 1, 1, REC_F_WAV);   // mimo tabulku
    rec_cat_add(&c, (store_id_t){ STORE_KIND_REC, -1 }, 1, 1, REC_F_WAV);
    rec_cat_finish(&c);
    CHECK(c.n == 1 && c.it[0].time == 160 && c.it[0].size == 9000);
}

static bool match_kind(const rec_item_t *it, void *ctx)
{
    return it->kind == *(const int *)ctx;
}

static bool match_third(const rec_item_t *it, void *ctx)
{
    (void)ctx;
    return it->index % 3 == 0;
}

// Projde seznam od zacatku starsimi strankami a zpet; kazda polozka prave jednou.
static void walk(rec_match_t match, void *ctx, int total)
{
    static unsigned char seen[REC_CAT_TABLE];
    memset(seen, 0, sizeof(seen));
    rec_page_t p;
    rec_item_t key, first[200];
    int pages = 0, sum = 0;
    rec_cat_page(&c, match, ctx, REC_FROM_START, NULL, &p);
    CHECK(!p.newer);
    for (;;) {
        CHECK(p.total == total && p.first == (total ? sum + 1 : 0));
        CHECK(p.n == (total - sum < REC_CAT_PAGE ? total - sum : REC_CAT_PAGE));
        for (int i = 0; i < p.n; i++) {
            CHECK(!seen[p.idx[i]]);
            seen[p.idx[i]] = 1;
            CHECK(match == NULL || match(&c.it[p.idx[i]], ctx));
        }
        sum += p.n;
        CHECK(p.older == (sum < total));
        if (p.n > 0) {
            first[pages++] = c.it[p.idx[0]];
        }
        if (!p.older) {
            break;
        }
        key = c.it[p.idx[p.n - 1]];
        rec_cat_page(&c, match, ctx, REC_OLDER, &key, &p);
        CHECK(p.newer);
    }
    CHECK(sum == total);
    for (int i = pages - 1; i > 0; i--) {
        rec_cat_page(&c, match, ctx, REC_NEWER, &first[i], &p);
        CHECK(p.n == REC_CAT_PAGE && p.first == (i - 1) * REC_CAT_PAGE + 1 && p.older);
        CHECK(rec_cmp(&c.it[p.idx[0]], &first[i - 1]) == 0 && p.newer == (i > 1));
    }
}

static void test_paging(void)
{
    static const int sizes[] = { 0, 1, 20, 21, 45 };
    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
        rec_cat_begin(&c);
        for (int i = 0; i < sizes[s]; i++) {
            rec_cat_add(&c, REC(i), 1000u + (unsigned)i, 1, REC_F_WAV);
        }
        rec_cat_finish(&c);
        walk(NULL, NULL, sizes[s]);
    }
    // stejny cas a bez casu
    rec_cat_begin(&c);
    for (int i = 0; i < 30; i++) {
        rec_cat_add(&c, i % 2 ? REC(i) : TASK(i), 5000, 1, REC_F_WAV);
    }
    for (int i = 100; i < 105; i++) {
        rec_cat_add(&c, REC(i), 0, 1, REC_F_WAV);
    }
    rec_cat_finish(&c);
    walk(NULL, NULL, 35);
    int rec = STORE_KIND_REC, task = STORE_KIND_TASK;
    walk(match_kind, &rec, 20);
    walk(match_kind, &task, 15);
    for (int i = 30; i < 35; i++) {
        CHECK(c.it[i].time == 0 && c.it[i].index == 134 - i);   // bez casu nakonec
    }
}

static void test_match(void)
{
    rec_cat_begin(&c);
    for (int i = 0; i < 100; i++) {
        rec_cat_add(&c, REC(i), 1000u + (unsigned)i, 1, REC_F_WAV);
    }
    rec_cat_finish(&c);
    walk(match_third, NULL, 34);
}

static void test_deleted_key(void)
{
    rec_cat_begin(&c);
    for (int i = 0; i < 45; i++) {
        if (i != 25) {      // 25 = posledni na prvni strance, mezitim smazana
            rec_cat_add(&c, REC(i), 1000u + (unsigned)i, 1, REC_F_WAV);
        }
    }
    rec_cat_finish(&c);
    rec_item_t key = { .time = 1025, .index = 25, .kind = STORE_KIND_REC };
    rec_page_t p;
    rec_cat_page(&c, NULL, NULL, REC_OLDER, &key, &p);
    CHECK(p.n == 20 && c.it[p.idx[0]].index == 24 && p.first == 20);
    rec_cat_page(&c, NULL, NULL, REC_NEWER, &key, &p);          // novejsich je jen 19 -> prvni stranka cela
    CHECK(p.n == 20 && p.first == 1 && c.it[p.idx[0]].index == 44 && !p.newer);
    key = (rec_item_t){ .time = 1, .index = 0, .kind = STORE_KIND_REC };
    rec_cat_page(&c, NULL, NULL, REC_OLDER, &key, &p);          // za koncem -> posledni stranka
    CHECK(p.n == 20 && p.first == 25 && !p.older && p.newer);
}

static void test_cap(void)
{
    static int perm[5000];
    for (int i = 0; i < 5000; i++) {
        perm[i] = i;
    }
    srand(7);
    for (int i = 4999; i > 0; i--) {
        int j = rand() % (i + 1), t = perm[i];
        perm[i] = perm[j];
        perm[j] = t;
    }
    rec_cat_begin(&c);
    for (int i = 0; i < 5000; i++) {
        int k = perm[i] / 2;
        bool wav = perm[i] % 2;
        rec_cat_add(&c, REC(k), 1000u + (unsigned)k + (wav ? 0 : 60), 1, wav ? REC_F_WAV : REC_F_TXT);
    }
    rec_cat_finish(&c);
    CHECK(c.n == REC_CAT_MAX && c.more);
    for (int i = 0; i < c.n; i++) {
        if (c.it[i].index != 2499 - i || c.it[i].flags != (REC_F_WAV | REC_F_TXT)) {
            printf("FAIL orez %d\n", i);
            s_fail++;
            break;
        }
    }
    walk(NULL, NULL, REC_CAT_MAX);
}

static void test_key(void)
{
    char k[24];
    rec_item_t it = { .time = 4000000000u, .index = 52, .kind = STORE_KIND_REC };
    rec_item_t r;
    CHECK(rec_key_format(&it, k, sizeof(k)) > 0 && strcmp(k, "4000000000-r52") == 0);
    CHECK(rec_key_parse(k, &r) && rec_cmp(&it, &r) == 0);
    CHECK(rec_key_parse("0-t9999", &r) && r.kind == STORE_KIND_TASK && r.index == 9999 && r.time == 0);
    CHECK(rec_key_format(&it, k, 5) == -1);
    static const char *const bad[] = { "", "1", "1-", "1-r", "1-x5", "1-r10000", "-1-r5", "1-r5x",
                                       "4294967296-r5", "99999999999999999999-r5", "+1-r5", " 1-r5",
                                       "1-r-5", "1-r+5" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (rec_key_parse(bad[i], &r)) {
            printf("FAIL klic '%s'\n", bad[i]);
            s_fail++;
        }
    }
}

int main(void)
{
    test_merge();
    test_paging();
    test_match();
    test_deleted_key();
    test_cap();
    test_key();
    printf(s_fail ? "test_rec_catalog: %d FAIL\n" : "test_rec_catalog OK\n", s_fail);
    return s_fail != 0;
}

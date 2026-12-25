// Host test: types_form (list of recording types from the portal form).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "types_form.h"

static types_cfg_t s_cur, s_out;

// Body with a valid rev. Fields missing in `rows` get their defaults: rows 0 and 1
// hold Meeting and Todo, the others are empty.
static types_form_res_t apply(const char *rows)
{
    static const char *const def[2][2] = { { "1", "Meeting" }, { "2", "Todo" } };
    char body[TYPES_BODY_MAX + 1], key[12];
    int n = snprintf(body, sizeof(body), "rev=%08x&%s", (unsigned)types_rev(&s_cur), rows);
    for (int i = 0; i < TYPES_MAX; i++) {
        for (int k = 0; k < 2; k++) {
            snprintf(key, sizeof(key), "%s%d=", k ? "name" : "id", i);
            if (strstr(rows, key) == NULL) {
                n += snprintf(body + n, sizeof(body) - (size_t)n, "&%s%s", key,
                              i < 2 ? def[i][k] : k ? "" : "0");
            }
        }
    }
    assert(n < (int)sizeof(body));
    return types_form_apply(&s_cur, body, (size_t)n, &s_out);
}

int main(void)
{
    types_default(&s_cur, true, false, 75);

    assert(apply("keep0=1") == TYPES_FORM_NO_CHANGE);
    assert(s_out.n == 2);
    assert(apply("keep0=0") == TYPES_FORM_OK && !s_out.t[0].keep);

    assert(apply("keep0=1&name2=Napad&keep2=1") == TYPES_FORM_OK);
    assert(s_out.n == 3 && s_out.t[2].id == 3 && s_out.t[2].keep && s_out.next == 4);
    assert(strcmp(s_out.t[2].name, "Napad") == 0 && s_out.first == 75);
    assert(apply("keep0=1&name7=Napad") == TYPES_FORM_OK && s_out.n == 3 && s_out.t[2].id == 3);

    assert(apply("keep0=1&name0=Porada") == TYPES_FORM_OK);
    assert(s_out.t[0].id == 1 && strcmp(s_out.t[0].name, "Porada") == 0 && s_out.t[0].keep);
    assert(apply("keep0=1&name0=+Porada+") == TYPES_FORM_OK && strcmp(s_out.t[0].name, "Porada") == 0);

    assert(apply("del0=1") == TYPES_FORM_OK && s_out.n == 1 && s_out.t[0].id == 2);
    assert(apply("del0=1&name0=%3C") == TYPES_FORM_OK && s_out.n == 1);
    assert(apply("del0=1&del1=1") == TYPES_FORM_EMPTY);
    assert(apply("del0=1&name2=Meeting") == TYPES_FORM_OK && s_out.t[1].id == 3);
    assert(apply("keep0=1&name2=Napad&del2=1") == TYPES_FORM_NO_CHANGE);
    assert(apply("name0=Porada&name2=++") == TYPES_FORM_BAD_NAME);

    assert(apply("name0=todo") == TYPES_FORM_DUP_NAME);
    assert(apply("name2=MEETING") == TYPES_FORM_DUP_NAME);

    static const char *const bad[] = { "name0=+++", "name0=a%2Cb", "name0=%3Cb%3E", "name0=%22x",
                                       "name1=", "name0=12345678901234567", "name2=%C5%BE" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(apply(bad[i]) == TYPES_FORM_BAD_NAME);
    }

    assert(apply("id1=9") == TYPES_FORM_STALE);
    assert(apply("id1=1") == TYPES_FORM_STALE);
    assert(apply("id1=0") == TYPES_FORM_STALE);     // Todo is missing
    assert(apply("name0=%zz") == TYPES_FORM_BAD);
    assert(apply("id1=2x") == TYPES_FORM_BAD);
    assert(apply("id1=") == TYPES_FORM_BAD);
    static const char other[] = "rev=0&id0=1&name0=Meeting";
    assert(types_form_apply(&s_cur, other, strlen(other), &s_out) == TYPES_FORM_STALE);
    static const char norev[] = "id0=1&name0=Meeting";
    assert(types_form_apply(&s_cur, norev, strlen(norev), &s_out) == TYPES_FORM_BAD);

    // the longest form: 8 full names, everything ticked but the deletion
    char body[TYPES_BODY_MAX * 2];
    int n = snprintf(body, sizeof(body), "rev=%08x", (unsigned)types_rev(&s_cur));
    for (int i = 0; i < TYPES_MAX; i++) {
        n += snprintf(body + n, sizeof(body) - (size_t)n, "&id%d=%d&name%d=Dlouhy+nazev+c+%d&keep%d=1",
                      i, i < 2 ? i + 1 : 0, i, i, i);
    }
    assert(n + 8 * 7 + 8 * 4 <= TYPES_BODY_MAX);    // del<i>=1 and 5-digit ids fit too
    assert(types_form_apply(&s_cur, body, (size_t)n, &s_out) == TYPES_FORM_OK);
    assert(s_out.n == TYPES_MAX && s_out.t[7].id == 8 && s_out.next == 9);

    printf("test_types_form OK\n");
    return 0;
}

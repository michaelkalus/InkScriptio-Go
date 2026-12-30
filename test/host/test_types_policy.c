// Host test: what an upload asks the server for, and which type a recording has
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "types_policy.h"

#define FIRST 75
#define R(task, i, ty, tg, st) (&(type_rec_t){ task, i, ty, tg, st })

static void check(const type_rec_t *r, bool legacy_keep, bool keep, const char *tag)
{
    upload_policy_t p = types_upload_policy(r, FIRST, legacy_keep);
    assert(p.keep == keep);
    assert(strcmp(p.tag, tag) == 0);
}

int main(void)
{
    // complete new recordings: their own snapshot, never server.txt
    check(R(false, 80, "3", "Napad", "1"), false, true, "Napad");
    check(R(false, 80, "2", "Todo", "0"), true, false, "Todo");
    check(R(false, 10, "2", "Todo", "0"), true, false, "Todo");
    // older firmware: tag by prefix, retention from server.txt
    check(R(false, 74, "", "", ""), true, true, "schuzka");
    check(R(false, 74, "", "", ""), false, false, "schuzka");
    check(R(true, 200, "", "", ""), true, true, "ukol");
    check(R(true, 200, "", "", ""), false, false, "ukol");
    // new, but the type is lost or incomplete: never leave the audio there
    check(R(false, 75, "", "", ""), true, false, "");
    check(R(false, 80, "2", "Todo", ""), true, false, "Todo");
    check(R(false, 80, "2", "Todo", "yes"), true, false, "Todo");
    check(R(false, 80, "2", "a,b", "1"), true, false, "");
    check(R(false, 80, "x", "Todo", "1"), true, false, "Todo");
    check(R(false, 80, "0", "Todo", "1"), true, false, "Todo");
    check(R(false, 80, "", "Todo", "1"), true, false, "Todo");
    check(R(false, 10, "", "Todo", ""), true, false, "Todo");
    check(R(true, 10, "?", "", ""), true, false, "");

    assert(types_rec_id(R(false, 74, "", "", ""), FIRST) == TYPE_ID_MEETING);
    assert(types_rec_id(R(true, 5, "", "", ""), FIRST) == TYPE_ID_TODO);
    assert(types_rec_id(R(false, 80, "7", "X", "1"), FIRST) == 7);
    assert(types_rec_id(R(false, 80, "", "", ""), FIRST) == 0);
    assert(types_rec_id(R(false, 80, "?", "X", "1"), FIRST) == 0);
    printf("test_types_policy OK\n");
    return 0;
}

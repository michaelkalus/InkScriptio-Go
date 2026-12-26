// Host test: format of /sdcard/types.txt (types_cfg)
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "types_cfg.h"

static types_cfg_t d;
#define P(s) types_parse(s, sizeof(s) - 1, &d)

static void test_defaults_round_trip(void)
{
    types_cfg_t c;
    char b[TYPES_TXT_MAX + 1];
    types_default(&c, true, false, 75);
    int n = types_format(&c, b, sizeof(b));
    assert(strcmp(b, "v=1\nnext=3\nfirst=75\ntype=1,1,Meeting\ntype=2,0,Todo\n") == 0);
    assert(n == (int)strlen(b));
    assert(types_parse(b, (size_t)n, &d));
    assert(d.n == 2 && d.next == 3 && d.first == 75);
    assert(d.t[0].id == 1 && d.t[0].keep && strcmp(d.t[0].name, "Meeting") == 0);
    assert(d.t[1].id == 2 && !d.t[1].keep && strcmp(d.t[1].name, "Todo") == 0);
    assert(types_find(&d, 2) == 1 && types_find(&d, 9) == -1);
    assert(types_cycle(&d, 1) == 2 && types_cycle(&d, 2) == 1 && types_cycle(&d, 99) == 1);
    assert(types_format(&c, b, 10) == -1);
}

static void test_edited_on_a_computer(void)
{
    assert(P("v=1\r\nfirst=1\r\ntype=7,0,Napad\r\n"));
    assert(d.n == 1 && d.next == 8 && strcmp(d.t[0].name, "Napad") == 0);
    assert(types_cycle(&d, 7) == 7);
    assert(P("# moje typy\n\nv=1\nfirst=1\nnext=2\ncolor=x\ntype=7,0,Napad"));   // no final LF
    assert(d.next == 8);
    assert(P("v=1\nfirst=1\nnext=40\ntype=7,0,Napad\n") && d.next == 40);
}

static void test_damaged(void)
{
    assert(P("v=1\nfirst=1\ntype=7,0,Napad\n"));
    assert(!P(""));
    assert(!P("\xEF\xBB\xBFv=1\nfirst=1\ntype=1,1,A\n"));
    assert(!P("v=1\nfirst=1\n"));
    assert(!P("first=1\ntype=1,1,A\n"));
    assert(!P("v=1\nv=1\nfirst=1\ntype=1,1,A\n"));
    assert(!P("v=2\nfirst=1\ntype=1,1,A\n"));
    assert(!P("v=1\ntype=1,1,A\n"));
    assert(!P("v=1\nfirst=x\ntype=1,1,A\n"));
    assert(!P("v=1\nfirst=70000\ntype=1,1,A\n"));
    assert(!P("v=1\nfirst=1\nnext=\ntype=1,1,A\n"));
    assert(!P("v=1\nfirst=1\ntype=1,1,A\ntype=1,0,B\n"));
    assert(!P("v=1\nfirst=1\ntype=1,1,Todo\ntype=2,0,TODO\n"));
    assert(!P("v=1\nfirst=1\ntype=1,2,A\n"));
    assert(!P("v=1\nfirst=1\ntype=1,1\n"));
    assert(!P("v=1\nfirst=1\ntype=0,1,A\n"));
    assert(!P("v=1\nfirst=1\ntype=65001,1,A\n"));
    assert(!P("v=1\nfirst=1\ntype=1,1,A\0B\n"));
    assert(!P("v=1\nfirst=1\ntype=1,1,12345678901234567\n"));
    assert(d.n == 1 && d.t[0].id == 7);     // failures leave the output unchanged
}

static void test_capacity(void)
{
    types_cfg_t c = { .n = TYPES_MAX, .next = TYPE_ID_MAX, .first = 10000 };
    for (int i = 0; i < TYPES_MAX; i++) {
        c.t[i].id = (uint16_t)(TYPE_ID_MAX - i);
        snprintf(c.t[i].name, sizeof(c.t[i].name), "123456789012345%d", i);
    }
    char b[TYPES_TXT_MAX + 1];
    int n = types_format(&c, b, sizeof(b));
    assert(n > 0 && types_parse(b, (size_t)n, &d) && d.n == TYPES_MAX);
    strcat(b, "type=5,1,Devaty\n");
    assert(!types_parse(b, strlen(b), &d));
}

static void test_names(void)
{
    assert(types_name_ok("Porada 1_a-b") && types_name_ok("1234567890123456"));
    assert(!types_name_ok("") && !types_name_ok(" a") && !types_name_ok("a "));
    assert(!types_name_ok("12345678901234567") && !types_name_ok("a,b") && !types_name_ok("a<b"));
    assert(!types_name_ok("a\"b") && !types_name_ok("\xC3\xBAkol"));
}

int main(void)
{
    test_defaults_round_trip();
    test_edited_on_a_computer();
    test_damaged();
    test_capacity();
    test_names();
    printf("test_types_cfg OK\n");
    return 0;
}

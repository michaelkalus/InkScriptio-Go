// Host test: store_inf (format trvaleho stavu nahravky .inf).
#include <stdio.h>
#include <string.h>
#include "store_inf.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)
#define OK(s)  CHECK(store_inf_check(s, strlen(s)) == STORE_INF_OK)
#define BAD(s) CHECK(store_inf_check(s, strlen(s)) == STORE_INF_BAD)

int main(void)
{
    // a key whose value does not fit is still there
    static const char two[] = "v=1\ntag=Todo\nempty=\n";
    CHECK(store_inf_has(two, sizeof(two) - 1, "tag"));
    CHECK(store_inf_has(two, sizeof(two) - 1, "empty"));
    CHECK(!store_inf_has(two, sizeof(two) - 1, "ta"));
    CHECK(!store_inf_has(two, sizeof(two) - 1, "type"));

    char b[STORE_INF_MAX + 1] = "";
    char v[80];

    // zalozeni, pridani, odebrani
    int n = store_inf_set(b, 0, sizeof(b), "job", "abc");
    CHECK(n == (int)strlen(b) && strcmp(b, "v=1\njob=abc\n") == 0);
    n = store_inf_set(b, (size_t)n, sizeof(b), "txt", "off");
    CHECK(strcmp(b, "v=1\njob=abc\ntxt=off\n") == 0);
    CHECK(store_inf_check(b, (size_t)n) == STORE_INF_OK);
    n = store_inf_set(b, (size_t)n, sizeof(b), "txt", NULL);
    CHECK(strcmp(b, "v=1\njob=abc\n") == 0);
    n = store_inf_set(b, (size_t)n, sizeof(b), "txt", NULL);   // odebrat, co neni
    CHECK(n == 12 && strcmp(b, "v=1\njob=abc\n") == 0);

    // klice z budoucnosti a poradi zustanou
    strcpy(b, "v=1\ntype=Todo\ndone=1\njob=x\n");
    n = store_inf_set(b, strlen(b), sizeof(b), "job", "y");
    CHECK(strcmp(b, "v=1\ntype=Todo\ndone=1\njob=y\n") == 0);
    n = store_inf_set(b, (size_t)n, sizeof(b), "type", "Meeting porada");
    CHECK(strcmp(b, "v=1\ntype=Meeting porada\ndone=1\njob=y\n") == 0);
    n = store_inf_set(b, (size_t)n, sizeof(b), "type", "Todo");

    // cteni
    CHECK(store_inf_get(b, (size_t)n, "job", v, sizeof(v)) && strcmp(v, "y") == 0);
    CHECK(!store_inf_get(b, (size_t)n, "jo", v, sizeof(v)));
    CHECK(!store_inf_get(b, (size_t)n, "jobs", v, sizeof(v)));
    CHECK(!store_inf_get(b, (size_t)n, "job", v, 1));
    CHECK(store_inf_get(b, (size_t)n, "job", v, 2));

    // neplatna zmena nesmi nic zmenit
    char before[STORE_INF_MAX + 1];
    strcpy(before, b);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "job", "a\nb") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "job", "\xc5\x99") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "Job", "a") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "", "a") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "abcdefghijklmnopq", "a") == -1);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "v", "2") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, sizeof(b), "v", NULL) == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, (size_t)n + 2, "date", "123456") == -1 && strcmp(b, before) == 0);
    // vejde se presne: "date=1\n" = 7 B + NUL
    CHECK(store_inf_set(b, (size_t)n, (size_t)n + 7, "date", "1") == -1 && strcmp(b, before) == 0);
    CHECK(store_inf_set(b, (size_t)n, (size_t)n + 8, "date", "1") == n + 7);
    // nad STORE_INF_MAX ani s vetsim bufferem
    char big[STORE_INF_MAX + 200] = "";
    char val[1001];
    memset(val, 'x', 1000);
    val[1000] = '\0';
    n = store_inf_set(big, 0, sizeof(big), "a", val);
    CHECK(n == 4 + 2 + 1000 + 1);
    CHECK(store_inf_set(big, (size_t)n, sizeof(big), "b", "0123456789012345678") == -1);

    // poskozeny obsah se nemeni
    strcpy(b, "nesmysl");
    CHECK(store_inf_set(b, 7, sizeof(b), "job", "x") == -1 && strcmp(b, "nesmysl") == 0);

    // duplicity: plati posledni, zapis je sjednoti
    strcpy(b, "v=1\njob=a\nx=1\njob=b\n");
    CHECK(store_inf_get(b, strlen(b), "job", v, sizeof(v)) && strcmp(v, "b") == 0);
    CHECK(store_inf_set(b, strlen(b), sizeof(b), "job", "c") > 0);
    CHECK(strcmp(b, "v=1\njob=c\nx=1\n") == 0);

    // upraveno rucne: CRLF, prazdny radek, chybejici posledni konec radku
    strcpy(b, "v=1\r\njob=x\r\n\r\ntxt=off");
    OK(b);
    CHECK(store_inf_get(b, strlen(b), "job", v, sizeof(v)) && strcmp(v, "x") == 0);
    CHECK(store_inf_get(b, strlen(b), "txt", v, sizeof(v)) && strcmp(v, "off") == 0);
    n = store_inf_set(b, strlen(b), sizeof(b), "srv", "1");
    CHECK(n > 0 && store_inf_check(b, (size_t)n) == STORE_INF_OK);
    CHECK(store_inf_get(b, (size_t)n, "txt", v, sizeof(v)) && strcmp(v, "off") == 0);
    CHECK(store_inf_get(b, (size_t)n, "srv", v, sizeof(v)) && strcmp(v, "1") == 0);

    // platnost
    OK("v=1\n");
    OK("v=1\njob=\n");
    OK("v=1\na=b=c\n");
    BAD("");
    BAD("\n");
    BAD("v=2\n");
    BAD("v=1\nv=1\n");
    BAD("job=x\n");
    BAD("v=1\nxx\n");
    BAD("v=1\n=x\n");
    BAD("v=1\nJob=x\n");
    BAD("v=1\nx=\xc5\x99\n");
    BAD("v=1\nx=a\rb\n");
    CHECK(store_inf_check("v=1\n\0\0", 6) == STORE_INF_BAD);
    CHECK(store_inf_check(NULL, 0) == STORE_INF_BAD);

    if (s_fail == 0) {
        printf("store_inf: all checks passed\n");
    }
    return s_fail != 0;
}

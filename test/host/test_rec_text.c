// Host test: rec_text (hledani v prepisu, nadpis, rez na hranici znaku).
#include <stdio.h>
#include <string.h>
#include "rec_text.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

// "Zavolat Novákovi\nkvůli nabídce"
static const char TXT[] = "Zavolat Nov\xC3\xA1kovi\nkv\xC5\xAFli nab\xC3\xAD" "dce";

static bool found(const char *q, const char *text)
{
    rec_find_t f;
    CHECK(rec_find_init(&f, q));
    return rec_find_feed(&f, text, strlen(text));
}

static void test_split(void)
{
    static const char *const hit[] = { "novak", "NOV\xC3\x81K", "novakovi kvuli", "nabidce",
                                       "Zavolat", "novakovi  \t kvuli" };
    size_t n = strlen(TXT);
    for (size_t h = 0; h < sizeof(hit) / sizeof(hit[0]); h++) {
        for (size_t cut = 0; cut <= n; cut++) {
            rec_find_t f;
            CHECK(rec_find_init(&f, hit[h]));
            bool a = rec_find_feed(&f, TXT, cut);
            bool b = a || rec_find_feed(&f, TXT + cut, n - cut);
            if (!b) {
                printf("FAIL %s, rez %zu\n", hit[h], cut);
                s_fail++;
            }
        }
        rec_find_t f;   // po jednom bajtu
        CHECK(rec_find_init(&f, hit[h]));
        bool any = false;
        for (size_t i = 0; i < n; i++) {
            any = rec_find_feed(&f, TXT + i, 1) || any;
        }
        CHECK(any);
    }
    CHECK(!found("novakova", TXT));
    CHECK(!found("nabidcex", TXT));
}

static void test_find(void)
{
    CHECK(found("aab", "aaab"));
    CHECK(found("ababac", "abababac"));
    CHECK(found("novak", "NOVA\xCC\x81K"));              // rozlozene A + carka
    CHECK(found("prilis zlutoucky kun", "P\xC5\x99\xC3\xADli\xC5\xA1 \xC5\xBElu\xC5\xA5ou\xC4\x8Dk\xC3\xBD k\xC5\xAF\xC5\x88"));
    CHECK(found("\xE2\x82\xAC" "5", "cena \xE2\x82\xAC" "5"));   // ostatni znaky beze zmeny
    CHECK(!found("ab", "a\xC5" "c"));                    // useknuty znak uprostred
    CHECK(found("bc", "a\xC5" "bc"));                    // a za nim se hleda dal
    CHECK(!found("ax", "a\xC3\x97x"));                   // krat neni pismeno
    CHECK(rec_find_feed(&(rec_find_t){ 0 }, "x", 1) == false);

    rec_find_t f;
    CHECK(rec_find_init(&f, "novak"));
    CHECK(!rec_find_feed(&f, "nov", 3));
    rec_find_reset(&f);
    CHECK(!rec_find_feed(&f, "ak", 2));                  // shoda se neprenasi mezi soubory
    CHECK(rec_find_feed(&f, " novak", 6));
}

static void test_query(void)
{
    rec_find_t f;
    char q[66];
    CHECK(!rec_find_init(&f, ""));
    CHECK(!rec_find_init(&f, "a"));
    CHECK(!rec_find_init(&f, "  "));
    CHECK(!rec_find_init(&f, " a "));
    CHECK(!rec_find_init(&f, "\xE2\x82\xAC"));           // jeden znak, tri bajty
    CHECK(rec_find_init(&f, " ab "));
    memset(q, 'a', 65);
    q[65] = '\0';
    CHECK(!rec_find_init(&f, q));
    q[64] = '\0';
    CHECK(rec_find_init(&f, q) && rec_find_feed(&f, q, 64));
}

static void test_title(void)
{
    char o[32];
    const char *t = "  Zavolat\n Nov\xC3\xA1kovi ";
    CHECK(rec_title(t, strlen(t), o, sizeof(o)) == 17 && strcmp(o, "Zavolat Nov\xC3\xA1kovi") == 0);
    CHECK(rec_title(" \n\t ", 4, o, sizeof(o)) == 0 && o[0] == '\0');
    CHECK(rec_title("", 0, o, sizeof(o)) == 0);
    CHECK(rec_title("a\0b\x01" "c", 5, o, sizeof(o)) == 5 && strcmp(o, "a b c") == 0);
    // presne se vejde / o znak vic
    CHECK(rec_title("abcdefg", 7, o, 8) == 7 && strcmp(o, "abcdefg") == 0);
    CHECK(rec_title("abcdefgh", 8, o, 8) == 7 && strcmp(o, "abcd...") == 0);
    // rez nesmi rozseknout znak: "abc" + a s carkou
    CHECK(rec_title("abc\xC3\xA1" "defgh", 10, o, 8) == 6 && strcmp(o, "abc...") == 0);
    // vstup useknuty uprostred znaku
    CHECK(rec_title("ab\xC3", 3, o, sizeof(o)) == 2 && strcmp(o, "ab") == 0);
}

static void test_cut(void)
{
    CHECK(rec_cut("a\xC5", 2) == 1);
    CHECK(rec_cut("a\xC5\x99", 3) == 3);
    CHECK(rec_cut("a\xE2\x82", 3) == 1);
    CHECK(rec_cut("a\xF0\x9F\x98", 4) == 1);
    CHECK(rec_cut("a\xF0\x9F\x98\x80", 5) == 5);
    CHECK(rec_cut("abc", 3) == 3 && rec_cut("", 0) == 0);
    CHECK(rec_cut("\x80\x80\x80\x80", 4) == 4);
    CHECK(rec_cut("\xC5", 1) == 1);                      // vzdy pokroci
}

static bool date_is(time_t t, const char *want)
{
    char b[24];
    rec_date(t, b, sizeof(b));
    if (strcmp(b, want) != 0) {
        printf("  datum %s, cekam %s\n", b, want);
    }
    return strcmp(b, want) == 0;
}

// UTC -> cas v CR (letni cas od posledni nedele v breznu do posledni v rijnu, 01:00 UTC)
static void test_date(void)
{
    CHECK(date_is(0, ""));
    CHECK(date_is(1797981760, "23.12.2026 00:22"));      // 22.12. 23:22 UTC, pres pulnoc
    CHECK(date_is(1782907200, "01.07.2026 14:00"));
    CHECK(date_is(1774745999, "29.03.2026 01:59"));
    CHECK(date_is(1774746000, "29.03.2026 03:00"));
    CHECK(date_is(1792889999, "25.10.2026 02:59"));
    CHECK(date_is(1792890000, "25.10.2026 02:00"));
    CHECK(date_is(1798761600, "01.01.2027 01:00"));
}

static bool dur_is(uint32_t size, const char *want)
{
    char d[16];
    rec_duration(size, d, sizeof(d));
    return strcmp(d, want) == 0;
}

// 16 kHz mono 16 bit = 32000 B/s after a 44 B header
static void test_duration(void)
{
    CHECK(dur_is(0, "0:00"));
    CHECK(dur_is(44, "0:00"));
    CHECK(dur_is(44 + 32000u * 59, "0:59"));
    CHECK(dur_is(44 + 32000u * 60 - 1, "0:59"));
    CHECK(dur_is(44 + 32000u * 95, "1:35"));
    CHECK(dur_is(44 + 32000u * 3725, "1:02:05"));
}

int main(void)
{
    test_duration();
    test_date();
    test_split();
    test_find();
    test_query();
    test_title();
    test_cut();
    printf(s_fail ? "test_rec_text: %d FAIL\n" : "test_rec_text OK\n", s_fail);
    return s_fail != 0;
}

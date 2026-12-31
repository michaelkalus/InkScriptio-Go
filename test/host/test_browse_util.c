// Host test cistych helperu browse UI (browse_util).
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "browse_util.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

// Validni UTF-8 (kompletni sekvence) v prvnich n bajtech?
static bool utf8_valid(const unsigned char *s, int n)
{
    int i = 0;
    while (i < n) {
        unsigned char c = s[i];
        int need;
        if (c < 0x80) need = 0;
        else if (c >= 0xC2 && c <= 0xDF) need = 1;
        else if (c >= 0xE0 && c <= 0xEF) need = 2;
        else if (c >= 0xF0 && c <= 0xF4) need = 3;
        else return false;
        for (int k = 1; k <= need; k++) {
            if (i + k >= n || (s[i + k] & 0xC0) != 0x80) return false;
        }
        i += need + 1;
    }
    return true;
}

static void test_trim_basic(void)
{
    CHECK(browse_utf8_trim("abcd", 4) == 4);
    CHECK(browse_utf8_trim("a\xC4\x8D", 3) == 3);            // "a" + c-hacek kompletni
    CHECK(browse_utf8_trim("ab\xC4", 3) == 2);               // useknuty 2B znak
    CHECK(browse_utf8_trim("ab\xE2", 3) == 2);               // useknuty 3B (tri tecky) po 1 B
    CHECK(browse_utf8_trim("ab\xE2\x80", 4) == 2);           // ... po 2 B
    CHECK(browse_utf8_trim("ab\xE2\x80\xA6", 5) == 5);       // kompletni
    CHECK(browse_utf8_trim("a\xF0\x9F\x98", 4) == 1);        // emoji useknute po 3 B
    CHECK(browse_utf8_trim("a\xF0\x9F\x98\x80", 5) == 5);
    // neplatne bajty se NEorezavaji
    CHECK(browse_utf8_trim("abc\x80", 4) == 4);
    CHECK(browse_utf8_trim("abc\xC0", 4) == 4);
    CHECK(browse_utf8_trim("abc\xFF", 4) == 4);
    CHECK(browse_utf8_trim("a\x80\x80\x80\x80", 5) == 5);
    // degenerovane
    CHECK(browse_utf8_trim("", 0) == 0);
    CHECK(browse_utf8_trim("\xC4", 1) == 0);                 // fill < 4 smi vratit 0
}

static void test_trim_czech_every_cut(void)
{
    // "Prilis zlutoucky kun upel dabelske ody ... :) konec" s diakritikou (hex escapy)
    const char *t = "P\xC5\x99\xC3\xADli\xC5\xA1 \xC5\xBElu\xC5\xA5ou\xC4\x8Dk\xC3\xBD "
                    "k\xC5\xAF\xC5\x88 \xC3\xBAp\xC4\x9Bl \xC4\x8F\xC3\xA1\x62\x65lsk\xC3\xA9 "
                    "\xC3\xB3\x64y \xE2\x80\xA6 \xF0\x9F\x98\x80 konec";
    int n = (int)strlen(t);
    for (int fill = 1; fill <= n; fill++) {
        int r = browse_utf8_trim(t, fill);
        CHECK(r >= fill - 3 && r <= fill);
        CHECK(utf8_valid((const unsigned char *)t, r));
    }
    CHECK(browse_utf8_trim(t, n) == n);
}

static void test_trim_fuzz(void)
{
    srand(12345);
    char buf[64];
    for (int it = 0; it < 200000 && fails < 10; it++) {
        int fill = 4 + rand() % 60;
        for (int i = 0; i < fill; i++) {
            buf[i] = (char)(rand() & 0xFF);
        }
        int r = browse_utf8_trim(buf, fill);
        CHECK(r >= fill - 3 && r <= fill && r > 0);
    }
}

static void test_date(void)
{
    char d[8];
    browse_fmt_date(0, d, sizeof(d));
    CHECK(strcmp(d, "--") == 0);
    browse_fmt_date((time_t)-5, d, sizeof(d));
    CHECK(strcmp(d, "--") == 0);
    browse_fmt_date((time_t)315532800, d, sizeof(d));       // 1980-01-01 FATFS default
    CHECK(strcmp(d, "--") == 0);
    browse_fmt_date((time_t)1786320000, d, sizeof(d));      // 2026-08-10T00:00:00Z
    CHECK(strcmp(d, "08-10") == 0);
    browse_fmt_date((time_t)1786406399, d, sizeof(d));      // 2026-08-10T23:59:59Z
    CHECK(strcmp(d, "08-10") == 0);
    browse_fmt_date((time_t)1577836800, d, sizeof(d));      // 2020-01-01T00:00:00Z (hranice)
    CHECK(strcmp(d, "01-01") == 0);
    char small[3];
    browse_fmt_date((time_t)1786320000, small, sizeof(small));  // orez, NUL-terminovane
    CHECK(strlen(small) == 2);
}

static void test_list_first(void)
{
    CHECK(browse_list_first(0, 0, 6, 0) == 0);
    CHECK(browse_list_first(3, 2, 6, 0) == 0);
    CHECK(browse_list_first(10, 5, 6, 0) == 0);
    CHECK(browse_list_first(10, 6, 6, 0) == 1);
    CHECK(browse_list_first(10, 9, 6, 1) == 4);
    CHECK(browse_list_first(10, 0, 6, 4) == 0);   // wrap kurzoru na zacatek
    CHECK(browse_list_first(10, 3, 6, 4) == 3);
    CHECK(browse_list_first(5, 4, 6, 3) == 0);    // total <= rows -> vzdy 0
    for (int total = 1; total <= 70; total++) {
        for (int sel = 0; sel < total; sel++) {
            for (int prev = 0; prev < total; prev += 3) {
                int f = browse_list_first(total, sel, 6, prev);
                int maxf = total > 6 ? total - 6 : 0;
                CHECK(f >= 0 && f <= maxf && f <= sel && sel < f + 6);
                if (fails > 10) return;
            }
        }
    }
}

// A page before a known offset starts at an arbitrary byte: skipping must leave
// it at a character, and the text up to the end stays whole.
static void test_skip(void)
{
    CHECK(browse_utf8_skip("abc", 3) == 0);
    CHECK(browse_utf8_skip("", 0) == 0);
    CHECK(browse_utf8_skip("\x99" "a", 2) == 1);
    CHECK(browse_utf8_skip("\x82\xAC" "a", 3) == 2);
    CHECK(browse_utf8_skip("\x80\x80\x80\x80", 4) == 3);   // invalid text: at most 3
    CHECK(browse_utf8_skip("\x82", 1) == 1);
    const char *t = "P\xC5\x99\xC3\xAD\xC5\xA1 \xE2\x82\xAC \xF0\x9F\x98\x80 z";
    for (int i = 0; t[i] != '\0'; i++) {
        int at = i + browse_utf8_skip(t + i, (int)strlen(t + i));
        CHECK(((unsigned char)t[at] & 0xC0) != 0x80);
    }
}

int main(void)
{
    test_skip();
    test_trim_basic();
    test_trim_czech_every_cut();
    test_trim_fuzz();
    test_date();
    test_list_first();
    if (fails) {
        printf("test_browse_util: %d FAIL\n", fails);
        return 1;
    }
    printf("test_browse_util: OK\n");
    return 0;
}

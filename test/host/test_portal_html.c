// Host test ciste logiky web portalu (portal_html).
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "portal_html.h"

static void test_escape(void)
{
    char b[64];
    assert(portal_html_escape("a<b>&\"c'", b, sizeof(b)) == 27);
    assert(strcmp(b, "a&lt;b&gt;&amp;&quot;c&#39;") == 0);
    // text, ktery uz vypada jako entita, se escapuje znovu (zadne dvoji dekodovani)
    assert(portal_html_escape("&amp;&#39;", b, sizeof(b)) == 18);
    assert(strcmp(b, "&amp;amp;&amp;#39;") == 0);
    assert(portal_html_escape("", b, sizeof(b)) == 0 && b[0] == '\0');
    assert(portal_html_escape(NULL, b, sizeof(b)) == 0 && b[0] == '\0');
    // UTF-8 (SSID s diakritikou) projde beze zmeny
    assert(portal_html_escape("S\xC3\xAD\xC5\xA5", b, sizeof(b)) == 5);
    assert(strcmp(b, "S\xC3\xAD\xC5\xA5") == 0);
}

static void test_escape_bounds(void)
{
    char b[8];
    memset(b, 'X', sizeof(b));
    // "ab" + "&amp;" = 7 znaku + NUL = 8 -> vejde se presne
    assert(portal_html_escape("ab&", b, 8) == 7);
    assert(strcmp(b, "ab&amp;") == 0);
    // o bajt mene -> entita se nesmi useknout v pulce
    assert(portal_html_escape("ab&", b, 7) == 2);
    assert(strcmp(b, "ab") == 0);
    // cap 1 -> jen NUL; cap 0 -> nic se nezapise
    b[0] = 'X';
    assert(portal_html_escape("abc", b, 1) == 0 && b[0] == '\0');
    b[0] = 'X';
    assert(portal_html_escape("abc", b, 0) == 0 && b[0] == 'X');
    // za hranici cap se nepise
    char g[6] = { 'X', 'X', 'X', 'X', 'Z', 'Z' };
    assert(portal_html_escape("<<<<", g, 4) == 0);
    assert(g[0] == '\0' && g[4] == 'Z' && g[5] == 'Z');
    assert(portal_html_escape("abcdef", g, 4) == 3);
    assert(strcmp(g, "abc") == 0 && g[4] == 'Z');
}

static int fmt(char *out, size_t cap, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = portal_vformat(out, cap, f, ap);
    va_end(ap);
    return n;
}

// A translated text cut at the end of the buffer never ends with half a character.
static void test_vformat(void)
{
    char b[8];
    assert(fmt(b, sizeof(b), "%d-%s", 12, "ab") == 5 && strcmp(b, "12-ab") == 0);
    assert(fmt(b, sizeof(b), "abcdef\xC5\x99") == 6 && strcmp(b, "abcdef") == 0);
    assert(fmt(b, sizeof(b), "abcde\xC5\x99") == 7 && strcmp(b, "abcde\xC5\x99") == 0);
    assert(fmt(b, sizeof(b), "abcde\xC5\x99x") == 7 && strcmp(b, "abcde\xC5\x99") == 0);
    assert(fmt(b, sizeof(b), "abcde\xE2\x82\xAC") == 5 && strcmp(b, "abcde") == 0);
    assert(fmt(b, sizeof(b), "abcd\xF0\x9F\x98\x80") == 4 && strcmp(b, "abcd") == 0);
    assert(fmt(b, sizeof(b), "abcdefghij") == 7 && strcmp(b, "abcdefg") == 0);
    assert(fmt(b, 1, "abc") == 0 && b[0] == '\0');
    b[0] = 'X';
    assert(fmt(b, 0, "abc") == 0 && b[0] == 'X');
}

// Delkou omezeny vstup po kusech: NUL a ridici znaky -> mezera, \n a \t zustanou.
static void test_escape_n(void)
{
    char b[64];
    size_t used = 99;
    assert(portal_html_escape_n("<script>", 8, &used, b, sizeof(b)) == 14 && used == 8);
    assert(strcmp(b, "&lt;script&gt;") == 0);
    assert(portal_html_escape_n("a\0b\x01\r\n\tc\x7F", 9, &used, b, sizeof(b)) == 9 && used == 9);
    assert(memcmp(b, "a b  \n\tc ", 10) == 0);
    assert(portal_html_escape_n("P\xC5\x99", 3, &used, b, sizeof(b)) == 3 && strcmp(b, "P\xC5\x99") == 0);
    assert(portal_html_escape_n("", 0, &used, b, sizeof(b)) == 0 && used == 0 && b[0] == '\0');

    // maly vystup: entita se nerozsekne, volajici pokracuje od used
    const char *src = "ab<<\"&x";
    char all[64] = "";
    size_t off = 0, n = strlen(src);
    while (off < n) {
        char s[8];
        size_t w = portal_html_escape_n(src + off, n - off, &used, s, sizeof(s));
        assert(used > 0 && w < sizeof(s) && strlen(s) == w);
        strcat(all, s);
        off += used;
    }
    assert(strcmp(all, "ab&lt;&lt;&quot;&amp;x") == 0);
    // nevejde se ani jeden znak -> used 0, zadny zapis za cap
    assert(portal_html_escape_n("<", 1, &used, b, 4) == 0 && used == 0);
}

static void test_url_encode(void)
{
    char b[64];
    assert(portal_url_encode("a&b\"c d%e", b, sizeof(b)) == 17);
    assert(strcmp(b, "a%26b%22c%20d%25e") == 0);
    assert(portal_url_encode("P\xC5\x99+", b, sizeof(b)) == 10 && strcmp(b, "P%C5%99%2B") == 0);
    assert(portal_url_encode("Az09-_.~", b, sizeof(b)) == 8 && strcmp(b, "Az09-_.~") == 0);
    // nevejde se cele -> prazdny retezec (useknuty odkaz by hledal neco jineho)
    assert(portal_url_encode("a b", b, 5) == 0 && b[0] == '\0');
    assert(portal_url_encode("a b", b, 6) == 5);
}

static void test_size(void)
{
    char b[16];
    portal_fmt_size(0, b, sizeof(b));              assert(strcmp(b, "0 B") == 0);
    portal_fmt_size(1023, b, sizeof(b));           assert(strcmp(b, "1023 B") == 0);
    portal_fmt_size(1024, b, sizeof(b));           assert(strcmp(b, "1 kB") == 0);
    portal_fmt_size(1024 * 1024 - 1, b, sizeof(b)); assert(strcmp(b, "1023 kB") == 0);
    portal_fmt_size(1024 * 1024, b, sizeof(b));    assert(strcmp(b, "1.0 MB") == 0);
    portal_fmt_size(3670016, b, sizeof(b));        assert(strcmp(b, "3.5 MB") == 0);
    portal_fmt_size(5ULL * 1024 * 1024 * 1024, b, sizeof(b));
    assert(strcmp(b, "5120.0 MB") == 0);
    char w[32];
    portal_fmt_size(UINT64_MAX, w, sizeof(w));     assert(strcmp(w, "17592186044415.9 MB") == 0);
    portal_fmt_size(3221225472ULL, b, sizeof(b));  assert(strcmp(b, "3072.0 MB") == 0);
    char s[4];
    portal_fmt_size(123456789, s, sizeof(s));      assert(strlen(s) == 3);
}

static void test_allowed(void)
{
    assert(portal_file_allowed("rec_0001.wav"));
    assert(portal_file_allowed("REC_0001.WAV"));
    assert(portal_file_allowed("task_0007.txt"));
    assert(portal_file_allowed("task_0007.err"));
    // tajemstvi a markery
    assert(!portal_file_allowed("server.txt"));
    assert(!portal_file_allowed("wifi.txt"));
    assert(!portal_file_allowed("device.txt"));
    assert(!portal_file_allowed("tasks.txt"));
    assert(!portal_file_allowed("task_0007.snc"));
    assert(!portal_file_allowed("task_0007.snd"));
    assert(!portal_file_allowed("rec_0001.job"));
    assert(!portal_file_allowed("rec_0001"));
    // znaky, ktere by rozbily href / cestu
    assert(!portal_file_allowed("rec_\"x.wav"));
    assert(!portal_file_allowed("rec_<x>.wav"));
    assert(!portal_file_allowed("rec_a b.wav"));
    assert(!portal_file_allowed("rec_a&b.wav"));
    assert(!portal_file_allowed("rec_/x.wav"));
    assert(!portal_file_allowed("rec_%2e.wav"));
    assert(!portal_file_allowed("rec_take+1.wav"));
    assert(!portal_file_allowed("rec_a..wav"));
    assert(!portal_file_allowed("rec_..txt"));
    // delka: 63 B projde, 64 B ne (buffer /rec)
    char n[80];
    memset(n, 'a', sizeof(n));
    memcpy(n, "rec_", 4);
    memcpy(n + 59, ".wav", 5);
    assert(strlen(n) == 63 && portal_file_allowed(n));
    memcpy(n + 60, ".wav", 5);
    n[59] = 'a';
    assert(strlen(n) == 64 && !portal_file_allowed(n));
    assert(!portal_file_allowed(""));
    assert(!portal_file_allowed(NULL));
    assert(portal_name_kind("rec_0001.wav") == PORTAL_KIND_REC);
    assert(portal_name_kind("TASK_0001.WAV") == PORTAL_KIND_TASK);
    assert(portal_name_kind("other.wav") == PORTAL_KIND_OTHER);
    assert(portal_name_kind(NULL) == PORTAL_KIND_OTHER);
}

static void test_css(void)
{
    // bez externich zdroju a bez znaku, ktere by ukoncily <style>
    assert(strstr(portal_html_css, "url(") == NULL);
    assert(strstr(portal_html_css, "@import") == NULL);
    assert(strstr(portal_html_css, "http") == NULL);
    assert(strchr(portal_html_css, '<') == NULL);
    assert(strlen(portal_html_css) < 4096);
    // Portal je vzdy svetly jako webova aplikace InkScriptio (ta tmavy rezim nema).
    assert(strstr(portal_html_css, "prefers-color-scheme") == NULL);
    assert(strstr(portal_html_css, "color-scheme:light;") != NULL);
}

static void test_dns(void)
{
    // dotaz A na captive.apple.com, RD=1
    static const uint8_t q[] = {
        0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0,
        7, 'c','a','p','t','i','v','e', 5, 'a','p','p','l','e', 3, 'c','o','m', 0,
        0, 1, 0, 1 };
    static const uint8_t ip[4] = { 192, 168, 4, 1 };
    uint8_t out[128];
    int n = portal_dns_reply(q, sizeof(q), ip, out, sizeof(out));
    assert(n == (int)sizeof(q) + 16);
    assert(out[0] == 0x12 && out[1] == 0x34 && out[2] == 0x85 && out[3] == 0x80);
    assert(out[5] == 1 && out[7] == 1);
    assert(memcmp(out + 12, q + 12, sizeof(q) - 12) == 0);
    assert(out[sizeof(q)] == 0xC0 && out[sizeof(q) + 1] == 0x0C);
    assert(memcmp(out + n - 4, ip, 4) == 0 && out[n - 5] == 4);
    // AAAA -> prazdna odpoved
    uint8_t q6[sizeof(q)];
    memcpy(q6, q, sizeof(q));
    q6[sizeof(q) - 3] = 28;
    n = portal_dns_reply(q6, sizeof(q6), ip, out, sizeof(out));
    assert(n == (int)sizeof(q6) && out[7] == 0 && (out[2] & 0x80));
    // maly buffer, useknuty dotaz, odpoved misto dotazu, 2 otazky, komprese
    assert(portal_dns_reply(q, sizeof(q), ip, out, sizeof(q) + 15) == -1);
    for (size_t l = 0; l < sizeof(q); l++) {
        assert(portal_dns_reply(q, l, ip, out, sizeof(out)) == -1);
    }
    memcpy(q6, q, sizeof(q)); q6[2] = 0x81;
    assert(portal_dns_reply(q6, sizeof(q6), ip, out, sizeof(out)) == -1);
    memcpy(q6, q, sizeof(q)); q6[5] = 2;
    assert(portal_dns_reply(q6, sizeof(q6), ip, out, sizeof(out)) == -1);
    memcpy(q6, q, sizeof(q)); q6[12] = 0xC0;
    assert(portal_dns_reply(q6, sizeof(q6), ip, out, sizeof(out)) == -1);
    // label presahujici konec
    memcpy(q6, q, sizeof(q)); q6[12] = 63;
    assert(portal_dns_reply(q6, sizeof(q6), ip, out, sizeof(out)) == -1);
    assert(portal_dns_reply(NULL, 40, ip, out, sizeof(out)) == -1);
}

int main(void)
{
    // button and .btn set display, which would override the hidden attribute
    assert(strstr(portal_html_css, "[hidden]{display:none!important}") != NULL);
    test_dns();
    test_escape();
    test_escape_bounds();
    test_size();
    test_allowed();
    test_escape_n();
    test_vformat();
    test_url_encode();
    test_css();
    printf("test_portal_html OK (css %u B)\n", (unsigned)strlen(portal_html_css));
    return 0;
}

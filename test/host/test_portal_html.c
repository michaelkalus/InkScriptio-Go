// Host test ciste logiky web portalu (portal_html).
#include <assert.h>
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
    assert(strlen(portal_html_css) < 2560);
    assert(strstr(portal_html_css, "prefers-color-scheme:dark") != NULL);
}

int main(void)
{
    test_escape();
    test_escape_bounds();
    test_size();
    test_allowed();
    test_css();
    printf("test_portal_html OK (css %u B)\n", (unsigned)strlen(portal_html_css));
    return 0;
}

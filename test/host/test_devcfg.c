// Host test ciste prace s device.txt (devcfg).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "devcfg.h"

static char out[256];

static int set(const char *in, const char *k, const char *v)
{
    return devcfg_set(in, strlen(in), k, v, out, sizeof(out));
}

static void test_set_basic(void)
{
    assert(set("", "web_pass", "abc") == 13);
    assert(strcmp(out, "web_pass=abc\n") == 0);
    assert(set("orientation=left\n", "orientation", "right") > 0);
    assert(strcmp(out, "orientation=right\n") == 0);
    // ostatni radky a komentare beze zmeny, klic uprostred
    assert(set("# c\nweb_portal=on\nmic_gain=30\n", "web_portal", "off") > 0);
    assert(strcmp(out, "# c\nweb_portal=off\nmic_gain=30\n") == 0);
    // chybejici klic -> na konec
    assert(set("orientation=left\n", "mic_gain", "34.5") > 0);
    assert(strcmp(out, "orientation=left\nmic_gain=34.5\n") == 0);
    // bez koncoveho LF -> doplni se
    assert(set("orientation=left", "mic_gain", "1") > 0);
    assert(strcmp(out, "orientation=left\nmic_gain=1\n") == 0);
    // nahrada posledniho radku bez LF zachova stav bez LF
    assert(set("a=1\norientation=left", "orientation", "right") > 0);
    assert(strcmp(out, "a=1\norientation=right") == 0);
}

static void test_set_crlf_dups(void)
{
    assert(set("orientation=left\r\nweb_pass=x\r\n", "web_pass", "novy1234") > 0);
    assert(strcmp(out, "orientation=left\r\nweb_pass=novy1234\r\n") == 0);
    // pridani do CRLF souboru pouzije CRLF
    assert(set("orientation=left\r\n", "mic_gain", "5") > 0);
    assert(strcmp(out, "orientation=left\r\nmic_gain=5\r\n") == 0);
    // duplicitni klice -> vsechny (ctecky berou posledni)
    assert(set("web_pass=a\nx=1\nweb_pass=b\n", "web_pass", "c") > 0);
    assert(strcmp(out, "web_pass=c\nx=1\nweb_pass=c\n") == 0);
    // klic jako prefix jineho klice / s mezerou / zakomentovany se nemeni
    assert(set("web_pass2=a\n web_pass=b\n#web_pass=c\n", "web_pass", "d") > 0);
    assert(strcmp(out, "web_pass2=a\n web_pass=b\n#web_pass=c\nweb_pass=d\n") == 0);
    // puvodni hodnota s komentarem na radku se nahradi cela
    assert(set("web_pass=noter1234   # heslo\n", "web_pass", "novy1234") > 0);
    assert(strcmp(out, "web_pass=novy1234\n") == 0);
}

static void test_set_reject(void)
{
    // injekce radku pres hodnotu / klic
    assert(set("a=1\n", "web_pass", "x\nweb_portal=off") == -1);
    assert(set("a=1\n", "web_pass", "x\rweb_portal=off") == -1);
    assert(set("a=1\n", "web=pass", "x") == -1);
    assert(set("a=1\n", "", "x") == -1);
    assert(set("a=1\n", "k\n", "x") == -1);
    // '=' a '#' v hodnote jsou jen znaky hodnoty
    assert(set("", "web_pass", "a=b#c") > 0);
    assert(strcmp(out, "web_pass=a=b#c\n") == 0);
    // NUL ve vstupu
    assert(devcfg_set("a=1\0b=2\n", 8, "a", "2", out, sizeof(out)) == -1);
    // hranice bufferu: "k=v\n" = 4 B + NUL
    char small[5];
    assert(devcfg_set("", 0, "k", "v", small, 5) == 4 && strcmp(small, "k=v\n") == 0);
    assert(devcfg_set("", 0, "k", "v", small, 4) == -1 && small[0] == '\0');
    assert(devcfg_set("", 0, "k", "v", small, 0) == -1);
    assert(devcfg_set(NULL, 0, "k", "v", small, 5) == 4);
    assert(devcfg_set(NULL, 3, "k", "v", small, 5) == -1);
}

static void test_get(void)
{
    char v[16];
    const char *f = "orientation=left\r\nweb_pass=a\nweb_pass=b c \nmic_gain=";
    assert(devcfg_get(f, strlen(f), "orientation", v, sizeof(v)) && strcmp(v, "left") == 0);
    assert(devcfg_get(f, strlen(f), "web_pass", v, sizeof(v)) && strcmp(v, "b c ") == 0);
    // "mic_gain=" bez hodnoty = klic existuje s prazdnou hodnotou
    assert(devcfg_get(f, strlen(f), "mic_gain", v, sizeof(v)) && v[0] == '\0');
    assert(!devcfg_get(f, strlen(f), "web", v, sizeof(v)));
    assert(!devcfg_get(f, strlen(f), "orientation", v, 4));        // nevejde se
    assert(!devcfg_get("", 0, "a", v, sizeof(v)));
    // set -> get vraci novou hodnotu
    assert(set(f, "web_pass", "novy1234") > 0);
    assert(devcfg_get(out, strlen(out), "web_pass", v, sizeof(v)) && strcmp(v, "novy1234") == 0);
    assert(devcfg_get(out, strlen(out), "orientation", v, sizeof(v)) && strcmp(v, "left") == 0);
}

static void test_valid(void)
{
    assert(devcfg_valid_pass("noter1234"));
    assert(devcfg_valid_pass("a:b=c#d!~"));
    assert(!devcfg_valid_pass("short12"));
    assert(!devcfg_valid_pass("has space1"));
    assert(!devcfg_valid_pass("tab\there1"));
    assert(!devcfg_valid_pass("h\xC3\xA1\xC4\x8Dky123"));
    assert(!devcfg_valid_pass(""));
    assert(!devcfg_valid_pass(NULL));
    char p[80];
    memset(p, 'a', sizeof(p));
    p[47] = '\0'; assert(devcfg_valid_pass(p));
    p[47] = 'a'; p[48] = '\0'; assert(!devcfg_valid_pass(p));

    assert(devcfg_valid_orientation("left") && devcfg_valid_orientation("right"));
    assert(!devcfg_valid_orientation("LEFT") && !devcfg_valid_orientation("") &&
           !devcfg_valid_orientation(NULL));
    assert(devcfg_valid_onoff("on") && devcfg_valid_onoff("off") && !devcfg_valid_onoff("1"));

    assert(devcfg_valid_gain("0") && devcfg_valid_gain("34.5") && devcfg_valid_gain("42") &&
           devcfg_valid_gain("42.0") && devcfg_valid_gain("7.9"));
    assert(!devcfg_valid_gain("42.1") && !devcfg_valid_gain("43") && !devcfg_valid_gain("100") &&
           !devcfg_valid_gain("-1") && !devcfg_valid_gain("1e1") && !devcfg_valid_gain("3.") &&
           !devcfg_valid_gain(".5") && !devcfg_valid_gain("3.45") && !devcfg_valid_gain("") &&
           !devcfg_valid_gain("3,5") && !devcfg_valid_gain(" 3") && !devcfg_valid_gain(NULL));
}

static void test_editable(void)
{
    assert(devcfg_editable("", 0) && devcfg_editable(NULL, 0));
    assert(devcfg_editable("a=1\r\nb=2", 8));
    assert(!devcfg_editable("\xEF\xBB\xBForientation=left\n", 20));
    assert(!devcfg_editable("a=1\0b=2\n", 8));
    assert(!devcfg_editable("orientation=left\rlegacy\n", 24));   // CR uprostred radku
    assert(devcfg_gain_tenths("34.5") == 345 && devcfg_gain_tenths("34") == 340 &&
           devcfg_gain_tenths("0") == 0 && devcfg_gain_tenths("42.1") == -1 &&
           devcfg_gain_tenths("34.50") == -1);
    char l[80];
    memset(l, '#', sizeof(l));
    l[60] = '\n';
    assert(devcfg_editable(l, 61));        // 60 B + LF
    l[60] = '#'; l[61] = '\n';
    assert(!devcfg_editable(l, 62));       // 61 B
    // dlouhy komentar, jehoz pokracovani by ctecka videla jako klic
    const char *evil = "# xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxweb_portal=off\n";
    assert(!devcfg_editable(evil, strlen(evil)));
    // nejdelsi radek, ktery web sam zapise, je editovatelny
    assert(strlen("web_pass=") + DEVCFG_PASS_MAX <= DEVCFG_LINE_MAX);
}

// Projde text po kusech dane velikosti (jako fread ve ctecce); vysledek nesmi
// zaviset na tom, kde kus konci.
static void web_scan(const char *text, size_t text_len, size_t step, devcfg_web_t *w)
{
    devcfg_web_begin(w);
    for (size_t pos = 0; pos < text_len; pos += step) {
        size_t n = text_len - pos < step ? text_len - pos : step;
        devcfg_web_feed(w, text + pos, n);
    }
    devcfg_web_end(w);
}

// Kazdy pripad se overi pro nekolik velikosti kusu (1 B, liche, cely soubor).
static void web_all(const char *text, size_t len, bool exp_off, bool exp_has, const char *exp_pass)
{
    static const size_t steps[] = { 1, 2, 3, 7, 64, 128, 4096 };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        devcfg_web_t w;
        web_scan(text, len, steps[i], &w);
        assert(w.portal_off == exp_off);
        assert(w.has_pass == exp_has);
        assert(strcmp(w.pass, exp_has ? exp_pass : "") == 0);
    }
}
#define WEB(txt, off, has, pass) web_all(txt, sizeof(txt) - 1, off, has, pass)

static void test_web(void)
{
    WEB("", false, false, "");
    WEB("orientation=left\nmic_gain=20\n", false, false, "");
    WEB("web_pass=tajneheslo\nweb_portal=off\n", true, true, "tajneheslo");
    // CRLF, posledni radek bez konce radku, kratke rucni heslo zustava platne
    WEB("web_portal=on\r\nweb_pass=abc\r\n", false, true, "abc");
    WEB("web_pass=bez konce radku", false, true, "bez konce radku");
    WEB("web_portal=off", true, false, "");
    // posledni vyskyt plati, i kdyz je neplatny (prazdny) -> heslo zarizeni
    WEB("web_pass=prvni123\nweb_pass=druhe456\n", false, true, "druhe456");
    WEB("web_pass=prvni123\nweb_pass=\n", false, false, "");
    WEB("web_pass=\r\n", false, false, "");
    // 47 B plati (i s CRLF), 48 B ne (zadny orezany prefix)
    WEB("web_pass=12345678901234567890123456789012345678901234567\n", false, true,
        "12345678901234567890123456789012345678901234567");
    WEB("web_pass=12345678901234567890123456789012345678901234567\r\n", false, true,
        "12345678901234567890123456789012345678901234567");
    WEB("web_pass=123456789012345678901234567890123456789012345678\n", false, false, "");
    // ridici znaky v hodnote: tab, CR uprostred, DEL, NUL -> vlastni heslo neplati
    WEB("web_pass=abc\tdefgh\n", false, false, "");
    WEB("web_pass=abcdefgh\rXYZ\n", false, false, "");
    WEB("web_pass=abc\x7f" "defgh\n", false, false, "");
    WEB("web_pass=abc\0defgh\nweb_portal=off\n", true, false, "");
    WEB("web_pass=\0abcdefgh\n", false, false, "");
    // NUL v jinem radku neovlivni dalsi radky
    WEB("neco\0neco\nweb_pass=dobreheslo\n", false, true, "dobreheslo");
    // web_portal: jen presne "off"; klic musi byt na zacatku radku
    WEB("web_portal=offf\n", false, false, "");
    WEB("web_portal=off\0\n", false, false, "");
    WEB("web_portal=off\nweb_portal=on\n", false, false, "");
    WEB("web_portal=off\r\n", true, false, "");
    WEB(" web_pass=odsazeno1\n#web_pass=komentar\n", false, false, "");
    // komentar za hodnotou je soucast hodnoty (jako driv)
    WEB("web_pass=heslo123 # pozn\n", false, true, "heslo123 # pozn");
    // prilis dlouhy radek: pokracovani se nikdy nevyklada jako klic - ani kdyz
    // je v nem NUL, a pro zadnou delku vyplne (hrany bufferu 64 i 128 B)
    for (int fill = 50; fill <= 140; fill++) {
        char big[600];
        size_t n = (size_t)sprintf(big, "web_pass=dobreheslo\n# ");
        memset(big + n, 'x', (size_t)fill); n += (size_t)fill;
        big[n - 3] = '\0';
        n += (size_t)sprintf(big + n, "web_pass=podvrh12");
        big[n++] = '\n';
        n += (size_t)sprintf(big + n, "web_portal=off\n");
        web_all(big, n, true, true, "dobreheslo");
    }
    {
        char big[600];
        // dlouhy radek zacinajici web_pass= -> vlastni heslo neplati
        size_t n = (size_t)sprintf(big, "web_pass=dobreheslo\nweb_pass=");
        memset(big + n, 'y', 200); n += 200;
        big[n++] = '\n';
        web_all(big, n, false, false, "");
        // dlouhy radek bez konce radku na konci souboru
        n = (size_t)sprintf(big, "web_portal=off\nweb_pass=dobreheslo\n");
        memset(big + n, 'z', 300); n += 300;
        web_all(big, n, true, true, "dobreheslo");
        n = (size_t)sprintf(big, "web_pass=dobreheslo\nweb_pass=");
        memset(big + n, 'z', 300); n += 300;
        web_all(big, n, false, false, "");
    }
}

int main(void)
{
    test_editable();
    test_set_basic();
    test_set_crlf_dups();
    test_set_reject();
    test_get();
    test_valid();
    test_web();
    printf("test_devcfg OK\n");
    return 0;
}

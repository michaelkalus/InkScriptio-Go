// Host test: uprava server.txt z portalu (server_form)
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "devcfg.h"
#include "server_form.h"

static const char OLD[] =
    "# muj server\r\nprovider=inkscriptio\r\nurl=https://a.example\r\n"
    "token=stary\r\nlanguage=cs\r\nneznamy=1\r\n";

static char out[SERVER_TXT_MAX + 1];
static size_t out_len;

static server_form_res_t apply(const char *in, const server_form_t *f)
{
    return server_form_apply(in, strlen(in), f, out, sizeof(out), &out_len);
}

static void assert_key(const char *key, const char *want)
{
    char v[SERVER_LINE_MAX + 2];
    assert(devcfg_get(out, out_len, key, v, sizeof(v)));
    assert(strcmp(v, want) == 0);
}

static server_form_t form(provider_kind_t kind, const char *url, const char *token, bool http)
{
    server_form_t f = { .kind = kind, .allow_http = http };
    snprintf(f.url, sizeof(f.url), "%s", url);
    snprintf(f.token, sizeof(f.token), "%s", token);
    return f;
}
#define INK PROVIDER_KIND_INKSCRIPTIO
#define OAI PROVIDER_KIND_OPENAI

static void prazdny_soubor(void)
{
    server_form_t f = form(INK, "https://a.example/", "tok1", false);
    assert(apply("", &f) == SERVER_FORM_OK);
    assert_key("url", "https://a.example");
    assert_key("token", "tok1");
    assert_key("provider", "inkscriptio");
    assert(out_len == strlen(out));
}

static void zmena_url_chce_token(void)
{
    server_form_t f = form(INK, "https://b.example", "", false);
    assert(apply(OLD, &f) == SERVER_FORM_NEED_TOKEN);
}

static void zmena_na_openai_smaze_stary_token(void)
{
    server_form_t f = form(OAI, "https://b.example", "", false);
    assert(apply(OLD, &f) == SERVER_FORM_OK);
    assert_key("token", "");
    assert_key("provider", "openai");
    // i kdyz adresa zustane stejna, jina sluzba stary token nedostane
    f = form(OAI, "https://a.example", "", false);
    assert(apply(OLD, &f) == SERVER_FORM_OK);
    assert_key("token", "");
}

static void inkscriptio_bez_tokenu(void)
{
    server_form_t f = form(INK, "https://a.example", "", false);
    assert(apply("url=https://a.example\n", &f) == SERVER_FORM_NEED_TOKEN);
    assert(apply("url=https://a.example\ntoken=\n", &f) == SERVER_FORM_NEED_TOKEN);
}

static void zachova_ostatni(void)
{
    server_form_t f = form(INK, "https://b.example", "novy", false);
    assert(apply(OLD, &f) == SERVER_FORM_OK);
    assert(strstr(out, "# muj server\r\n") != NULL);
    assert(strstr(out, "language=cs\r\n") != NULL);
    assert(strstr(out, "neznamy=1\r\n") != NULL);
    assert(strstr(out, "stary") == NULL);
    assert_key("token", "novy");
}

static void beze_zmeny(void)
{
    server_form_t f = form(INK, "https://a.example/", "", false);
    assert(apply(OLD, &f) == SERVER_FORM_NO_CHANGE);
    f = form(INK, "https://a.example", "stary", false);
    assert(apply(OLD, &f) == SERVER_FORM_NO_CHANGE);
    // jiny zapis tehoz serveru se srovna, ulozeny token zustava
    f = form(INK, "https://a.example", "", false);
    assert(apply("url=https://a.example///\ntoken=stary\n", &f) == SERVER_FORM_OK);
    assert_key("url", "https://a.example");
    assert_key("token", "stary");
}

static void novy_token_na_stejne_adrese(void)
{
    server_form_t f = form(INK, "https://a.example", "novy", false);
    assert(apply(OLD, &f) == SERVER_FORM_OK);
    assert_key("token", "novy");
    assert_key("url", "https://a.example");
}

static void http_jen_pro_openai_s_povolenim(void)
{
    server_form_t f = form(INK, "http://a.example", "t", false);
    assert(apply("", &f) == SERVER_FORM_BAD_URL);
    f.allow_http = true;
    assert(apply("", &f) == SERVER_FORM_BAD_URL);
    f = form(OAI, "http://10.0.0.5:9000", "", false);
    assert(apply("", &f) == SERVER_FORM_BAD_URL);
    f.allow_http = true;
    assert(apply("", &f) == SERVER_FORM_OK);
    assert_key("allow_insecure_http", "yes");
}

static void navrat_k_inkscriptio_zakaze_http(void)
{
    server_form_t f = form(INK, "https://a.example", "t", true);
    assert(apply("provider=openai\nurl=http://10.0.0.5\nallow_insecure_http=yes\n", &f) == SERVER_FORM_OK);
    assert_key("allow_insecure_http", "no");
    assert_key("provider", "inkscriptio");
}

static void neplatna_url(void)
{
    const char *bad[] = { "", "/", "a.example", "https://", "ftp://a.example",
                          "https://u@a.example", "https://a.example/x y", "https://a.example\n" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        server_form_t f = form(INK, bad[i], "t", false);
        assert(apply("", &f) == SERVER_FORM_BAD_URL);
    }
}

static void nejdelsi_url_a_token(void)
{
    server_form_t f = form(INK, "https://", "", false);
    memset(f.url + 8, 'a', SERVER_URL_MAX - 8);
    memset(f.token, 't', SERVER_TOKEN_MAX);
    assert(apply("", &f) == SERVER_FORM_OK);
    assert_key("url", f.url);
    assert_key("token", f.token);
}

// OpenAI project keys are about 160 characters long.
static void long_openai_key(void)
{
    char key[165];
    memset(key, 'k', sizeof(key) - 1);
    key[sizeof(key) - 1] = '\0';
    server_form_t f = form(OAI, "https://api.openai.com", key, false);
    assert(apply("", &f) == SERVER_FORM_OK);
    assert_key("token", key);
}

static void neplatny_token(void)
{
    const char *bad[] = { "a b", "a\nurl=https://zly.example", "a\r", "\x7f", "\xc3\xa1" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        server_form_t f = form(INK, "https://a.example", bad[i], false);
        assert(apply("", &f) == SERVER_FORM_BAD_TOKEN);
    }
}

static void neupravitelny_soubor(void)
{
    server_form_t f = form(INK, "https://a.example", "t", false);
    char line[300];
    memset(line, '#', sizeof(line));
    line[SERVER_LINE_MAX] = '\n';
    assert(server_form_editable(line, SERVER_LINE_MAX + 1));
    line[SERVER_LINE_MAX] = '#';
    line[SERVER_LINE_MAX + 1] = '\0';
    assert(apply(line, &f) == SERVER_FORM_NOT_EDITABLE);
    assert(apply("\xef\xbb\xbfurl=https://a.example\n", &f) == SERVER_FORM_NOT_EDITABLE);
    assert(apply("url=x\rtoken=y\n", &f) == SERVER_FORM_NOT_EDITABLE);
    assert(!server_form_editable("a\0b", 3));
    assert(server_form_editable("", 0));
}

// Ctecka: fgets do 256 B = radek vcetne CR nejvys 254 B + LF.
static void delka_radku_s_crlf(void)
{
    char line[SERVER_LINE_MAX + 2];
    memset(line, '#', sizeof(line));
    line[SERVER_LINE_MAX] = '\r';
    line[SERVER_LINE_MAX + 1] = '\n';
    assert(!server_form_editable(line, sizeof(line)));
    line[SERVER_LINE_MAX - 1] = '\r';
    line[SERVER_LINE_MAX] = '\n';
    assert(server_form_editable(line, SERVER_LINE_MAX + 1));
}

// Ctecka odmitne cely soubor i kvuli drivejsimu vadnemu vyskytu klice, takze
// ulozeni musi srovnat vsechny vyskyty, i kdyz posledni uz sedi.
static void opravi_vadny_duplicitni_klic(void)
{
    server_form_t f = form(INK, "https://a.example", "", false);
    assert(apply("provider=inkscriptio \nprovider=inkscriptio\n"
                 "url=https://a.example\ntoken=stary\n", &f) == SERVER_FORM_OK);
    assert(strstr(out, "inkscriptio \n") == NULL);
    assert_key("token", "stary");
}

static void vystup_se_nevejde(void)
{
    server_form_t f = form(INK, "https://b.example", "novy", false);
    char small[64];
    size_t n = 0;
    assert(server_form_apply(OLD, strlen(OLD), &f, small, sizeof(small), &n) == SERVER_FORM_TOO_LONG);
}

int main(void)
{
    prazdny_soubor();
    zmena_url_chce_token();
    zmena_na_openai_smaze_stary_token();
    inkscriptio_bez_tokenu();
    zachova_ostatni();
    beze_zmeny();
    novy_token_na_stejne_adrese();
    http_jen_pro_openai_s_povolenim();
    navrat_k_inkscriptio_zakaze_http();
    neplatna_url();
    nejdelsi_url_a_token();
    long_openai_key();
    neplatny_token();
    neupravitelny_soubor();
    delka_radku_s_crlf();
    opravi_vadny_duplicitni_klic();
    vystup_se_nevejde();
    printf("test_server_form OK\n");
    return 0;
}

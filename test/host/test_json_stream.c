// Host test inkrementalniho JSON scanneru odpovedi pollu (json_stream).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json_stream.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

// Sberac vystupu callbacku.
typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    size_t calls;
    size_t max_piece;
    long fail_after;   // >= 0: vrat chybu pri volani cislo fail_after (0-based)
} sink_t;

static int sink_cb(void *user, const char *b, size_t n)
{
    sink_t *s = user;
    if (s->fail_after >= 0 && (long)s->calls == s->fail_after) {
        s->calls++;
        return -1;
    }
    s->calls++;
    if (n > s->max_piece) {
        s->max_piece = n;
    }
    if (s->len + n > s->cap) {
        size_t nc = (s->len + n) * 2 + 64;
        s->buf = realloc(s->buf, nc);
        s->cap = nc;
    }
    memcpy(s->buf + s->len, b, n);
    s->len += n;
    return 0;
}

// Pripoji retezec do bufferu na pozici *p (volajici zajisti kapacitu).
static void put(char *buf, size_t *p, const char *s)
{
    size_t n = strlen(s);
    memcpy(buf + *p, s, n);
    *p += n;
}

static void sink_init(sink_t *s)
{
    memset(s, 0, sizeof(*s));
    s->fail_after = -1;
}

typedef struct {
    json_stream_rc_t rc;          // prvni chyba (feed nebo finish)
    char status[JSON_STREAM_STATUS_CAP];
    int has_t;
    int is_str;
} result_t;

// Nakrmi data po kusech velikosti chunk (0 = vse naraz).
static result_t run(const char *data, size_t len, size_t chunk, sink_t *s)
{
    json_stream_t js;
    json_stream_init(&js, sink_cb, s);
    result_t res;
    memset(&res, 0, sizeof(res));
    res.rc = JSON_STREAM_OK;
    if (chunk == 0) {
        chunk = len ? len : 1;
    }
    for (size_t i = 0; i < len && res.rc == JSON_STREAM_OK; i += chunk) {
        size_t n = (len - i < chunk) ? len - i : chunk;
        res.rc = json_stream_feed(&js, data + i, n);
    }
    if (res.rc == JSON_STREAM_OK) {
        res.rc = json_stream_finish(&js);
    }
    strncpy(res.status, json_stream_status(&js), sizeof(res.status) - 1);
    res.has_t = json_stream_has_transcript(&js);
    res.is_str = json_stream_transcript_is_string(&js);
    return res;
}

// Rozdeleni ve dvou bodech (split1, split2) -> 3 kusy.
static result_t run_split(const char *data, size_t len, size_t a, size_t b, sink_t *s)
{
    json_stream_t js;
    json_stream_init(&js, sink_cb, s);
    result_t res;
    memset(&res, 0, sizeof(res));
    res.rc = json_stream_feed(&js, data, a);
    if (res.rc == JSON_STREAM_OK) res.rc = json_stream_feed(&js, data + a, b - a);
    if (res.rc == JSON_STREAM_OK) res.rc = json_stream_feed(&js, data + b, len - b);
    if (res.rc == JSON_STREAM_OK) res.rc = json_stream_finish(&js);
    strncpy(res.status, json_stream_status(&js), sizeof(res.status) - 1);
    res.has_t = json_stream_has_transcript(&js);
    res.is_str = json_stream_transcript_is_string(&js);
    return res;
}

static result_t run_str(const char *data, size_t chunk, sink_t *s)
{
    return run(data, strlen(data), chunk, s);
}

// Ocekavany vysledek: OK, status, transcript == exp (UTF-8).
static void expect_ok(const char *json, const char *st, const char *exp)
{
    size_t len = strlen(json);
    size_t chunks[] = { 0, 1, 2, 3, 5, 7, 64 };
    for (size_t k = 0; k < sizeof(chunks) / sizeof(chunks[0]); k++) {
        sink_t s;
        sink_init(&s);
        result_t r = run(json, len, chunks[k], &s);
        CHECK(r.rc == JSON_STREAM_OK);
        CHECK(strcmp(r.status, st) == 0);
        if (exp != NULL) {
            CHECK(r.is_str);
            CHECK(s.len == strlen(exp) && (s.len == 0 || memcmp(s.buf, exp, s.len) == 0));
        } else {
            CHECK(!r.is_str);
            CHECK(s.len == 0);
        }
        if (r.rc != JSON_STREAM_OK || strcmp(r.status, st) != 0) {
            printf("  json=%s chunk=%zu rc=%d status=%s\n", json, chunks[k], r.rc, r.status);
        }
        free(s.buf);
    }
}

// Ocekavana chyba (feed nebo finish), pri jakemkoli deleni.
static void expect_err(const char *json)
{
    size_t chunks[] = { 0, 1, 3 };
    for (size_t k = 0; k < sizeof(chunks) / sizeof(chunks[0]); k++) {
        sink_t s;
        sink_init(&s);
        result_t r = run_str(json, chunks[k], &s);
        CHECK(r.rc != JSON_STREAM_OK);
        if (r.rc == JSON_STREAM_OK) {
            printf("  ocekavana chyba: %s\n", json);
        }
        free(s.buf);
    }
}

// Realisticka odpoved: status az za transcriptem, summary, ceske \u escapy,
// emoji (surrogate par), vsechny jednoduche escapy, vnorene hodnoty.
static const char *REAL =
    "{\"id\": 42, \"meta\": {\"transcript\": \"fake \\\"q\\\" \", \"a\": [1, -2.5e3, true, false, null, {\"x\": []}]},"
    " \"transcript\": \"Dobr\\u00fd den, \\u010dty\\u0159i \\u0159\\u00ed\\u010dn\\u00ed \\ud83d\\ude00 "
    "tab\\tnl\\nq\\\"bs\\\\sl\\/b\\bf\\fr\\r konec\","
    " \"summary\": \"Shrnut\\u00ed \\\"transcript\\\": \\\"x\\\"\", \"status\": \"done\"}\n";

static const char *REAL_EXP =
    "Dobr\xc3\xbd den, \xc4\x8dty\xc5\x99i \xc5\x99\xc3\xad\xc4\x8dn\xc3\xad \xf0\x9f\x98\x80 "
    "tab\tnl\nq\"bs\\sl/b\bf\fr\r konec";

static void test_real_splits(void)
{
    size_t len = strlen(REAL);
    size_t elen = strlen(REAL_EXP);
    expect_ok(REAL, "done", REAL_EXP);

    // Vsechna 2-way i 3-way deleni (a <= b) -> identicky vystup.
    int bad = 0;
    for (size_t a = 0; a <= len; a++) {
        for (size_t b = a; b <= len; b++) {
            sink_t s;
            sink_init(&s);
            result_t r = run_split(REAL, len, a, b, &s);
            if (r.rc != JSON_STREAM_OK || strcmp(r.status, "done") != 0 ||
                s.len != elen || memcmp(s.buf, REAL_EXP, elen) != 0) {
                bad++;
            }
            free(s.buf);
        }
    }
    CHECK(bad == 0);
}

static void test_basic_cases(void)
{
    // Ceske znaky pres \u.
    expect_ok("{\"status\":\"done\",\"transcript\":\"\\u010d\\u0159\\u00ed\"}", "done",
              "\xc4\x8d\xc5\x99\xc3\xad");
    // Surove UTF-8 bajty (bez ensure_ascii) projdou beze zmeny.
    expect_ok("{\"status\":\"done\",\"transcript\":\"\xc4\x8d\"}", "done", "\xc4\x8d");
    // Velka pismena v hex.
    expect_ok("{\"status\":\"done\",\"transcript\":\"\\u010D\\uD83D\\uDE00\"}", "done",
              "\xc4\x8d\xf0\x9f\x98\x80");
    // Prazdny transcript.
    expect_ok("{\"status\":\"done\",\"transcript\":\"\"}", "done", "");
    // transcript null / chybi / jiny typ.
    expect_ok("{\"status\":\"done\",\"transcript\":null}", "done", NULL);
    expect_ok("{\"status\":\"queued\"}", "queued", NULL);
    expect_ok("{\"status\":\"processing\",\"transcript\":{\"a\":\"b\"}}", "processing", NULL);
    expect_ok("{\"status\":\"error\",\"error\":\"whisper \\\"fail\\\"\"}", "error", NULL);
    // Prazdny objekt, bile znaky vsude.
    expect_ok("  {  }  \r\n\t", "", NULL);
    expect_ok(" { \"status\" : \"done\" , \"transcript\" : \"a\" } ", "done", "a");
    // Klic zapsany escapy je tentyz klic.
    expect_ok("{\"st\\u0061tus\":\"done\",\"tr\\u0061nscript\":\"x\"}", "done", "x");
    // Status jako ne-string -> "".
    expect_ok("{\"status\":5,\"transcript\":\"x\"}", "", "x");
    // Vnorene "status"/"transcript" se nepocitaji.
    expect_ok("{\"a\":{\"status\":\"done\",\"transcript\":\"no\"},\"b\":[\"transcript\"]}", "", NULL);
    // Dlouhy jiny klic (> KEY_CAP) zacinajici "transcript".
    expect_ok("{\"transcript_extra_long_key_name\":\"no\",\"status\":\"done\"}", "done", NULL);
    // \u0000 v transcriptu = NUL bajt.
    {
        sink_t s;
        sink_init(&s);
        result_t r = run_str("{\"transcript\":\"a\\u0000b\"}", 1, &s);
        CHECK(r.rc == JSON_STREAM_OK && s.len == 3 && memcmp(s.buf, "a\0b", 3) == 0);
        free(s.buf);
    }
}

static void test_surrogates(void)
{
    // Osamely high na konci stringu -> U+FFFD.
    expect_ok("{\"transcript\":\"a\\ud83d\"}", "", "a\xef\xbf\xbd");
    // High + normalni znak.
    expect_ok("{\"transcript\":\"\\ud83dx\"}", "", "\xef\xbf\xbdx");
    // High + jiny escape.
    expect_ok("{\"transcript\":\"\\ud83d\\n\"}", "", "\xef\xbf\xbd\n");
    // High + ne-low \u.
    expect_ok("{\"transcript\":\"\\ud83d\\u0041\"}", "", "\xef\xbf\xbd" "A");
    // High + high + low -> FFFD + emoji.
    expect_ok("{\"transcript\":\"\\ud83d\\ud83d\\ude00\"}", "", "\xef\xbf\xbd\xf0\x9f\x98\x80");
    // Osamely low.
    expect_ok("{\"transcript\":\"\\ude00z\"}", "", "\xef\xbf\xbdz");
    // Max kodovy bod U+10FFFF.
    expect_ok("{\"transcript\":\"\\udbff\\udfff\"}", "", "\xf4\x8f\xbf\xbf");
}

static void test_errors(void)
{
    expect_err("");
    expect_err("   ");
    expect_err("[]");
    expect_err("\"x\"");
    expect_err("{");
    expect_err("{\"status\":\"done\"");
    expect_err("{\"status\":\"done\",\"transcript\":\"abc");    // useknuto uvnitr stringu
    expect_err("{\"status\":\"done\",\"transcript\":\"abc\\u00");
    expect_err("{\"status\":\"done\",\"transcript\":\"abc\\");
    expect_err("{\"status\":\"done\"}x");                        // smeti za objektem
    expect_err("{\"status\":\"done\"}{}");
    expect_err("{\"status\" \"done\"}");
    expect_err("{\"status\":\"done\",}");
    expect_err("{,}");
    expect_err("{\"a\":[1,]}");
    expect_err("{\"a\":[1 2]}");
    expect_err("{\"a\":}");
    expect_err("{\"a\":tru}");
    expect_err("{\"a\":truex}");
    expect_err("{\"a\":nul}");
    expect_err("{\"a\":+1}");
    expect_err("{\"a\":{\"b\"}}");
    expect_err("{\"a\":[}");
    expect_err("{\"a\":{]}");
    expect_err("{a:1}");
    expect_err("{\"a\":\"\\x\"}");                              // neplatny escape
    expect_err("{\"a\":\"\\u12g4\"}");                           // neplatny hex
    expect_err("{\"a\":\"line\nbreak\"}");                      // surovy ridici znak
    // Duplicitni top-level klice.
    expect_err("{\"transcript\":\"a\",\"transcript\":\"b\"}");
    expect_err("{\"status\":\"done\",\"status\":\"done\"}");
    expect_err("{\"transcript\":null,\"transcript\":\"b\"}");
}

static void test_depth(void)
{
    char buf[256];
    // Hloubka presne MAX (top-level objekt + MAX-1 poli) -> OK.
    size_t p = 0;
    buf[p++] = '{';
    const char *k = "\"a\":";
    memcpy(buf + p, k, 4);
    p += 4;
    for (int i = 0; i < JSON_STREAM_MAX_DEPTH - 1; i++) buf[p++] = '[';
    for (int i = 0; i < JSON_STREAM_MAX_DEPTH - 1; i++) buf[p++] = ']';
    buf[p++] = '}';
    buf[p] = '\0';
    expect_ok(buf, "", NULL);

    // MAX + 1 -> ERR_DEPTH.
    p = 0;
    buf[p++] = '{';
    memcpy(buf + p, k, 4);
    p += 4;
    for (int i = 0; i < JSON_STREAM_MAX_DEPTH; i++) buf[p++] = '[';
    for (int i = 0; i < JSON_STREAM_MAX_DEPTH; i++) buf[p++] = ']';
    buf[p++] = '}';
    buf[p] = '\0';
    sink_t s;
    sink_init(&s);
    result_t r = run_str(buf, 0, &s);
    CHECK(r.rc == JSON_STREAM_ERR_DEPTH);
    free(s.buf);
}

static void test_status_overlong(void)
{
    // 15 znaku se vejde (CAP 16 vc. NUL), 16 uz ne.
    expect_ok("{\"status\":\"abcdefghijklmno\"}", "abcdefghijklmno", NULL);
    expect_ok("{\"status\":\"abcdefghijklmnop\"}", "", NULL);
    expect_ok("{\"status\":\"doneeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\",\"transcript\":\"x\"}", "", "x");
    // NUL ve statusu -> neznamy.
    expect_ok("{\"status\":\"do\\u0000ne\"}", "", NULL);
}

static void test_cb_error(void)
{
    // Chyba callbacku pri prvnim flush (konec stringu) -> ERR_CB, lepiva.
    sink_t s;
    sink_init(&s);
    s.fail_after = 0;
    json_stream_t js;
    json_stream_init(&js, sink_cb, &s);
    const char *j = "{\"transcript\":\"abc\",\"status\":\"done\"}";
    CHECK(json_stream_feed(&js, j, strlen(j)) == JSON_STREAM_ERR_CB);
    CHECK(json_stream_feed(&js, " ", 1) == JSON_STREAM_ERR_CB);
    CHECK(json_stream_finish(&js) == JSON_STREAM_ERR_CB);
    free(s.buf);

    // Chyba az ve druhem kusu dlouheho transcriptu.
    size_t n = JSON_STREAM_OUT_CAP * 3;
    char *big = malloc(n + 64);
    size_t p = 0;
    put(big, &p, "{\"transcript\":\"");
    for (size_t i = 0; i < n; i++) big[p++] = 'a';
    put(big, &p, "\"}");
    sink_init(&s);
    s.fail_after = 1;
    result_t r = run(big, p, 100, &s);
    CHECK(r.rc == JSON_STREAM_ERR_CB);
    CHECK(s.len == JSON_STREAM_OUT_CAP);
    free(s.buf);
    free(big);

    // NULL callback -> transcript se jen zvaliduje.
    json_stream_init(&js, NULL, NULL);
    CHECK(json_stream_feed(&js, j, strlen(j)) == JSON_STREAM_OK);
    CHECK(json_stream_finish(&js) == JSON_STREAM_OK);
    CHECK(strcmp(json_stream_status(&js), "done") == 0);
    CHECK(json_stream_transcript_is_string(&js));
}

// ~200 KB transcript (ensure_ascii: kazde c = \u010d, 6 B) pres maly out buffer.
static void test_large(void)
{
    const size_t reps = 40000;   // 40000 * (6 + 1) B ~ 280 KB vstup
    size_t cap = reps * 7 + 256;
    char *in = malloc(cap);
    size_t p = 0;
    put(in, &p, "{\"transcript\":\"");
    for (size_t i = 0; i < reps; i++) {
        memcpy(in + p, "\\u010dx", 7);
        p += 7;
    }
    put(in, &p, "\",\"summary\":\"s\",\"status\":\"done\"}");

    size_t chunks[] = { 1, 2048, 0 };
    for (size_t k = 0; k < 3; k++) {
        sink_t s;
        sink_init(&s);
        result_t r = run(in, p, chunks[k], &s);
        CHECK(r.rc == JSON_STREAM_OK);
        CHECK(strcmp(r.status, "done") == 0);
        CHECK(s.len == reps * 3);
        CHECK(s.max_piece <= JSON_STREAM_OUT_CAP);
        CHECK(s.calls >= (reps * 3) / JSON_STREAM_OUT_CAP);
        int ok = 1;
        for (size_t i = 0; i + 3 <= s.len && ok; i += 3) {
            ok = (memcmp(s.buf + i, "\xc4\x8dx", 3) == 0);
        }
        CHECK(ok);
        free(s.buf);
    }
    free(in);
}

// Rezim s klicem "text" (OpenAI-kompatibilni odpoved).
static void text_case(const char *json, size_t chunk, int exp_rc_ok, int exp_has,
                      int exp_str, const char *exp_text)
{
    sink_t sk;
    sink_init(&sk);
    json_stream_t js;
    json_stream_init_text(&js, sink_cb, &sk, "text");
    json_stream_rc_t rc = JSON_STREAM_OK;
    size_t len = strlen(json);
    for (size_t o = 0; o < len && rc == JSON_STREAM_OK; o += chunk) {
        size_t n = (len - o < chunk) ? len - o : chunk;
        rc = json_stream_feed(&js, json + o, n);
    }
    if (rc == JSON_STREAM_OK) {
        rc = json_stream_finish(&js);
    }
    CHECK((rc == JSON_STREAM_OK) == (exp_rc_ok != 0));
    if (rc == JSON_STREAM_OK) {
        CHECK((int)json_stream_has_transcript(&js) == exp_has);
        CHECK((int)json_stream_transcript_is_string(&js) == exp_str);
        if (exp_text != NULL) {
            CHECK(sk.len == strlen(exp_text) && memcmp(sk.buf, exp_text, sk.len) == 0);
        }
    }
    free(sk.buf);
}

static void test_text_mode(void)
{
    for (size_t chunk = 1; chunk <= 64; chunk += 7) {
        text_case("{\"text\":\"Ahoj sv\\u011bte\"}", chunk, 1, 1, 1, "Ahoj sv\xC4\x9Bte");
        // prazdny prepis je platny
        text_case("{\"text\":\"\"}", chunk, 1, 1, 1, "");
        // dalsi klice okolo, status je obycejny klic (i duplicitni nevadi)
        text_case("{\"status\":1,\"task\":\"transcribe\",\"text\":\"a\",\"status\":2,\"x\":[1,{\"text\":\"NE\"}]}",
                  chunk, 1, 1, 1, "a");
        // vnoreny text (verbose_json segments) se nebere jako prepis
        text_case("{\"segments\":[{\"text\":\"cast\"}]}", chunk, 1, 0, 0, "");
        // klic transcript v tomto rezimu nic neznamena
        text_case("{\"transcript\":\"x\"}", chunk, 1, 0, 0, "");
        // null / cislo / chybova obalka
        text_case("{\"text\":null}", chunk, 1, 1, 0, "");
        text_case("{\"text\":5}", chunk, 1, 1, 0, "");
        text_case("{\"error\":{\"message\":\"bad\",\"text\":\"NE\"}}", chunk, 1, 0, 0, "");
        // duplicitni text, useknuti, neobjekt
        text_case("{\"text\":\"a\",\"text\":\"b\"}", chunk, 0, 0, 0, NULL);
        text_case("{\"text\":\"useknu", chunk, 0, 0, 0, NULL);
        text_case("{\"text\":\"a\"", chunk, 0, 0, 0, NULL);
        text_case("\"jen text\"", chunk, 0, 0, 0, NULL);
        text_case("data: {\"text\":\"sse\"}", chunk, 0, 0, 0, NULL);
    }
}

int main(void)
{
    test_real_splits();
    test_basic_cases();
    test_surrogates();
    test_errors();
    test_depth();
    test_status_overlong();
    test_cb_error();
    test_large();
    test_text_mode();
    if (fails == 0) {
        printf("test_json_stream: OK\n");
        return 0;
    }
    printf("test_json_stream: %d FAIL\n", fails);
    return 1;
}

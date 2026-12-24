// Host test: del_policy (co jde u nahravky smazat a v jakem poradi).
#include <stdio.h>
#include <string.h>
#include "del_policy.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

#define EVERY (DEL_ALL | DEL_WAV | DEL_TXT)

static void test_allowed(void)
{
    const struct { del_view_t v; unsigned mask; bool warn; } t[] = {
        { { .wav = 1, .txt = 1, .txt_size = 50, .state = JOB_UI_DONE }, EVERY, false },
        // prazdny prepis zvuk nenahradi
        { { .wav = 1, .txt = 1, .txt_size = 0, .state = JOB_UI_DONE }, EVERY, true },
        { { .wav = 1, .state = JOB_UI_NO_TXT }, DEL_ALL, true },
        { { .wav = 1, .state = JOB_UI_NO_TXT, .inf_bad = 1 }, DEL_ALL, true },
        { { .txt = 1, .state = JOB_UI_DONE }, DEL_ALL, true },
        { { .wav = 1, .state = JOB_UI_ERROR }, DEL_ALL, true },
        { { .wav = 1, .state = JOB_UI_ON_WEB }, DEL_ALL, true },
        { { .wav = 1, .state = JOB_UI_PENDING }, 0, false },
        { { .wav = 1, .state = JOB_UI_PENDING, .no_server = 1 }, DEL_ALL, true },
        { { .wav = 1, .txt = 1, .state = JOB_UI_DONE, .busy = 1 }, 0, false },
        { { .wav = 1, .txt = 1, .state = JOB_UI_DONE, .io_error = 1 }, 0, false },
        { { .wav = 1, .state = JOB_UI_PENDING, .io_error = 1, .no_server = 1 }, 0, false },
        { { .wav = 1, .txt = 1, .state = JOB_UI_DONE, .leftover = 1 }, 0, false },
        { { .state = JOB_UI_PENDING, .no_server = 1 }, 0, false },
        // prepis i zvuk, ale poskozeny .inf: "jen prepis" by neslo zapamatovat (txt=off)
        { { .wav = 1, .txt = 1, .txt_size = 50, .state = JOB_UI_DONE,
            .inf_bad = 1 }, DEL_ALL | DEL_WAV, false },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        if (del_allowed(&t[i].v) != t[i].mask) {
            printf("FAIL radek %zu: maska %u, cekam %u\n", i, del_allowed(&t[i].v), t[i].mask);
            s_fail++;
        }
        if (t[i].mask != 0 && del_needs_warning(&t[i].v) != t[i].warn) {
            printf("FAIL radek %zu: varovani\n", i);
            s_fail++;
        }
    }
}

static void test_order(void)
{
    store_ext_t o[5];
    CHECK(del_order(DEL_ALL, o) == 5 && o[0] == STORE_WAV && o[1] == STORE_JOB &&
          o[2] == STORE_ERR && o[3] == STORE_TXT && o[4] == STORE_INF);
    CHECK(del_order(DEL_WAV, o) == 1 && o[0] == STORE_WAV);
    CHECK(del_order(DEL_TXT, o) == 1 && o[0] == STORE_TXT);
    CHECK(del_order((del_what_t)0, o) == 0 && del_order((del_what_t)(DEL_WAV | DEL_TXT), o) == 0);
}

static void test_stamp(void)
{
    const store_id_t id = { STORE_KIND_REC, 7 };
    const del_view_t b = { .wav = 1, .txt = 1, .state = JOB_UI_DONE, .wav_size = 1000,
                           .txt_size = 50, .wav_time = 111, .txt_time = 222 };
    const uint32_t s = del_stamp(&b, id, 5);
    CHECK(del_stamp(&b, id, 5) == s);
    del_view_t v = b;
    v.busy = true;
    CHECK(del_stamp(&v, id, 5) == s);
    CHECK(del_stamp(&b, id, 6) != s);
    CHECK(del_stamp(&b, (store_id_t){ STORE_KIND_TASK, 7 }, 5) != s);
    CHECK(del_stamp(&b, (store_id_t){ STORE_KIND_REC, 8 }, 5) != s);
#define DIFF(set) do { v = b; v.set; CHECK(del_stamp(&v, id, 5) != s); } while (0)
    DIFF(wav = false);
    DIFF(txt = false);
    DIFF(io_error = true);
    DIFF(inf_bad = true);
    DIFF(leftover = true);
    DIFF(no_server = true);
    DIFF(openai = true);
    DIFF(state = JOB_UI_ERROR);
    DIFF(wav_size = 1001);
    DIFF(txt_size = 51);
    DIFF(wav_time = 112);
    DIFF(txt_time = 223);
    // prohozene hodnoty dvou poli nejsou stejny stav
    v = b;
    v.wav_time = b.txt_time;
    v.txt_time = b.wav_time;
    CHECK(del_stamp(&v, id, 5) != s);
}

int main(void)
{
    test_allowed();
    test_order();
    test_stamp();
    printf(s_fail ? "test_del_policy: %d FAIL\n" : "test_del_policy OK\n", s_fail);
    return s_fail != 0;
}

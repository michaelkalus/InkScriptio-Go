// Host test: store_name (jmena a cesty souboru nahravky).
#include <stdio.h>
#include <string.h>
#include "store_name.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

int main(void)
{
    store_id_t id;
    store_ext_t e;
    char b[STORE_PATH_MAX];

    CHECK(store_name_parse("rec_0052.wav", &id, &e) && id.kind == STORE_KIND_REC &&
          id.index == 52 && e == STORE_WAV);
    CHECK(store_name_parse("TASK_0007.WAV.PART", &id, &e) && id.kind == STORE_KIND_TASK &&
          id.index == 7 && e == STORE_PART);
    CHECK(store_name_parse("rec_0000.txt", &id, &e) && id.index == 0 && e == STORE_TXT);
    CHECK(store_name_parse("rec_9999.inf", &id, &e) && id.index == 9999 && e == STORE_INF);
    CHECK(store_name_parse("task_0001.job", &id, &e) && e == STORE_JOB);
    CHECK(store_name_parse("task_0001.err", &id, &e) && e == STORE_ERR);

    static const char *const bad[] = {
        "", "rec_52.wav", "rec_00052.wav", "rec_0052.mp3", "rec_0052.wav.tmp", "rec_0052",
        "../rec_0052.wav", "server.txt", "rec_00a2.wav", "task_0001.txt.tmp",
        "rec_", "rec_005", "rec_0052.", "rec_0052.inf.new", "._rec_0052.wav", "rec_-052.wav",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!store_name_parse(bad[i], &id, &e));
    }
    CHECK(!store_name_parse(NULL, &id, &e));

    CHECK(strcmp(store_dir(STORE_WAV), "recordings") == 0);
    CHECK(strcmp(store_dir(STORE_PART), "recordings") == 0);
    CHECK(strcmp(store_dir(STORE_TXT), "transcripts") == 0);
    CHECK(strcmp(store_dir(STORE_INF), "system") == 0);
    CHECK(strcmp(store_dir(STORE_JOB), "system") == 0);
    CHECK(strcmp(store_dir(STORE_ERR), "system") == 0);
    CHECK(store_dir(STORE_EXT_COUNT) == NULL);

    store_id_t t = { STORE_KIND_TASK, 37 };
    int n = store_path("/sdcard", t, STORE_TXT, b, sizeof(b));
    CHECK(n == (int)strlen("/sdcard/transcripts/task_0037.txt") &&
          strcmp(b, "/sdcard/transcripts/task_0037.txt") == 0);
    CHECK(store_path("/sdcard", t, STORE_PART, b, sizeof(b)) > 0 &&
          strcmp(b, "/sdcard/recordings/task_0037.wav.part") == 0);
    CHECK(store_path("/sdcard", t, STORE_INF, b, sizeof(b)) > 0 &&
          strcmp(b, "/sdcard/system/task_0037.inf") == 0);
    CHECK(store_path("/sdcard", t, STORE_TXT, b, 10) == -1);
    // presne na hranici: delka + NUL se vejde, o bajt min ne
    CHECK(store_path("/sdcard", t, STORE_TXT, b, (size_t)n + 1) == n);
    CHECK(store_path("/sdcard", t, STORE_TXT, b, (size_t)n) == -1);
    CHECK(store_path("/sdcard", t, STORE_EXT_COUNT, b, sizeof(b)) == -1);
    t.index = 10000;
    CHECK(store_path("/sdcard", t, STORE_WAV, b, sizeof(b)) == -1);
    t.index = -1;
    CHECK(store_path("/sdcard", t, STORE_WAV, b, sizeof(b)) == -1);

    if (s_fail == 0) {
        printf("store_name: all checks passed\n");
    }
    return s_fail != 0;
}

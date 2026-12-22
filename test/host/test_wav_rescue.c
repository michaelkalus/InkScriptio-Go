// Host test zachrany prerusenych nahravek.
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include "wav_format.h"
#include "wav_rescue.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static char dir[60];
static char pbuf[4][200];
static const char *P(int i, const char *n) { snprintf(pbuf[i], 200, "%s/%s", dir, n); return pbuf[i]; }
static bool exists(const char *n) { struct stat s; return stat(P(3, n), &s) == 0; }

static void make(const char *name, size_t pcm, uint32_t data_size)
{
    wav_header_t h = { {'R','I','F','F'}, 36 + data_size, {'W','A','V','E'}, {'f','m','t',' '},
                       16, 1, 1, 16000, 32000, 2, 16, {'d','a','t','a'}, data_size };
    FILE *f = fopen(P(0, name), "wb");
    fwrite(&h, 1, sizeof(h), f);
    for (size_t i = 0; i < pcm; i++) fputc((int)(i % 251), f);
    fclose(f);
}

static void test_rescue(void)
{
    make("rec_0001.wav.part", 64001, 0);                 // lichy bajt navic
    struct utimbuf t = { 1700000000, 1700000000 };
    utime(P(0, "rec_0001.wav.part"), &t);
    CHECK(wav_rescue_file(P(0, "rec_0001.wav.part")));
    CHECK(!exists("rec_0001.wav.part") && exists("rec_0001.wav"));
    wav_header_t h;
    FILE *f = fopen(P(0, "rec_0001.wav"), "rb");
    CHECK(fread(&h, 1, sizeof(h), f) == sizeof(h));
    CHECK(h.data_size == 64000 && h.chunk_size == 64036 && h.sample_rate == 16000);
    bool same = true;
    for (int i = 0; i < 64001; i++) same = same && fgetc(f) == i % 251;
    CHECK(same);
    fclose(f);
    struct stat s;
    CHECK(stat(P(0, "rec_0001.wav"), &s) == 0 && s.st_mtime == 1700000000);
}

static void test_left_alone(void)
{
    make("rec_0002.wav.part", 64000, 0);
    make("rec_0002.wav", 100, 100);                      // hotovy .wav vedle
    make("rec_0003.wav.part", 64000, 64000);             // hlavicka uz dokoncena
    make("rec_0004.wav.part", 31999, 0);                 // pod 1 s
    fclose(fopen(P(0, "rec_0005.wav.part"), "wb"));      // prazdny (stary firmware)
    make("poznamka.part", 64000, 0);                     // neni .wav.part
    FILE *f = fopen(P(0, "rec_0006.wav.part"), "wb");    // cizi obsah
    for (int i = 0; i < 70000; i++) fputc('x', f);
    fclose(f);
    CHECK(wav_rescue_dir(dir) == 0);
    CHECK(exists("rec_0002.wav.part") && exists("rec_0002.wav") && exists("rec_0003.wav.part"));
    CHECK(exists("rec_0004.wav.part") && exists("rec_0005.wav.part") && exists("poznamka.part"));
    CHECK(exists("rec_0006.wav.part") && !exists("rec_0006.wav"));
}

static void test_dir_many(void)
{
    // Neopravitelne z predchoziho testu nesmi zablokovat zachranu dalsich.
    char n[40];
    for (int i = 10; i < 30; i++) {
        snprintf(n, sizeof(n), i % 2 ? "task_%04d.wav.part" : "TASK_%04d.WAV.PART", i);
        make(n, 32000, 0);
    }
    CHECK(wav_rescue_dir(dir) == 20);
    CHECK(exists("task_0011.wav") && exists("TASK_0010.WAV"));
    CHECK(wav_rescue_dir(dir) == 0);
    CHECK(wav_rescue_dir("/neexistuje") == 0);
}

int main(void)
{
    snprintf(dir, sizeof(dir), "/tmp/wavrescue%ld", (long)getpid());
    if (mkdir(dir, 0700) != 0) return 1;
    test_rescue();
    test_left_alone();
    test_dir_many();
    char cmd[100];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
    if (system(cmd) != 0) return 1;
    printf(fails ? "wav_rescue: %d FAIL\n" : "wav_rescue: OK\n", fails);
    return fails ? 1 : 0;
}

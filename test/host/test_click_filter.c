// Host test of lowering button clicks in a recording.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "click_filter.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

#define MS CLICK_RATE
#define N  (2000 * MS)

static int16_t in[N], out[N + CLICK_BUF], guarded[CLICK_MEM + 2000];
static int16_t *const mem = guarded + 1000;

// quiet room, or a voice of the given amplitude
static void room(int voice)
{
    srand(1);
    for (int i = 0; i < N; i++) {
        in[i] = (int16_t)(rand() % 41 - 20 + voice * sin(i * 0.08));
    }
}

static void add_click(int at)
{
    for (int i = 0; i < 40 * MS && at + i < N; i++) {
        double v = 30000 * exp(-i / (4.0 * MS)) * ((i / 3) % 2 ? -1 : 1) + in[at + i];
        in[at + i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

// Runs the whole input through; events come 'late' samples after their position.
static size_t run(const int *ev, int n_ev, int chunk, int late)
{
    click_filter_t c;
    click_filter_init(&c, mem);
    size_t o = 0, k;
    int e = 0;
    for (int i = 0; i < N; ) {
        int n = chunk < N - i ? chunk : N - i;
        click_filter_push(&c, in + i, (size_t)n);
        i += n;
        for (; e < n_ev && ev[e] + late <= i; e++) {
            click_filter_event(&c, (uint32_t)ev[e]);
        }
        while ((k = click_filter_pop(&c, out + o, 500, false)) > 0) {
            o += k;
        }
    }
    for (; e < n_ev; e++) {
        click_filter_event(&c, (uint32_t)ev[e]);
    }
    while ((k = click_filter_pop(&c, out + o, 500, true)) > 0) {
        o += k;
    }
    return o;
}

static int peak(const int16_t *b, int from, int to)
{
    int p = 0;
    for (int i = from; i < to; i++) {
        p = abs(b[i]) > p ? abs(b[i]) : p;
    }
    return p;
}

static bool same(int from, int to)
{
    return memcmp(in + from, out + from, (size_t)(to - from) * 2) == 0;
}

int main(void)
{
    // no event: every sample passes unchanged, even a loud bang
    memset(guarded, 0x5A, sizeof(guarded));
    room(1500);
    add_click(1000 * MS);
    in[5] = -32768;
    CHECK(run(NULL, 0, 2048, 0) == N && same(0, N));

    // click in a quiet room, the event comes 20 ms after the sound
    room(0);
    add_click(1000 * MS);
    int ev = 1020 * MS;
    CHECK(run(&ev, 1, 2048, 0) == N);
    CHECK(peak(out, 980 * MS, 1100 * MS) <= 110);           // floor -50 dBFS
    CHECK(same(0, 984 * MS) && same(1062 * MS, N));

    // click over a voice: not louder than the voice, words around stay exact
    room(1500);
    add_click(1000 * MS);
    CHECK(run(&ev, 1, 2048, 0) == N);
    CHECK(peak(out, 980 * MS, 1100 * MS) <= 1530);
    CHECK(peak(out, 1040 * MS, 1060 * MS) > 1300);          // the voice is back within 40 ms
    CHECK(same(0, 984 * MS) && same(1062 * MS, N));

    // the contact bounces: two bursts for one event, both end below -30 dBFS
    for (int gap = 25; gap <= 85; gap += 10) {
        room(300);
        add_click(960 * MS);
        add_click((960 + gap) * MS);
        CHECK(run(&ev, 1, 2048, 0) == N);
        int p = peak(out, 940 * MS, 1120 * MS);
        if (p > 1000) {
            printf("gap %d ms: peak %d\n", gap, p);
            fails++;
        }
    }

    // loud speech near the button is not touched
    room(6000);
    CHECK(run(&ev, 1, 2048, 0) == N && same(0, N));

    // event without a loud sound changes nothing
    room(1500);
    CHECK(run(&ev, 1, 2048, 0) == N && same(0, N));

    // a bang 300 ms away from the button is not a click
    add_click(1320 * MS);
    CHECK(run(&ev, 1, 2048, 0) == N && same(0, N));

    // release at the very start, press at the very end
    room(300);
    add_click(5 * MS);
    add_click(1980 * MS);
    int edge[2] = { 15 * MS, 1995 * MS };
    CHECK(run(edge, 2, 2048, 0) == N);
    CHECK(peak(out, 0, 100 * MS) <= 330 && peak(out, 1900 * MS, N) <= 330);

    // the size of the blocks and a delay of the event do not matter
    room(800);
    add_click(500 * MS);
    add_click(640 * MS);
    add_click(1500 * MS);
    int three[3] = { 510 * MS, 655 * MS, 1512 * MS };
    static int16_t ref[N];
    CHECK(run(three, 3, 2048, 0) == N);
    memcpy(ref, out, sizeof(ref));
    CHECK(peak(out, 0, N) <= 830);
    CHECK(run(three, 3, 333, 0) == N && memcmp(ref, out, sizeof(ref)) == 0);
    CHECK(run(three, 3, 1, 0) == N && memcmp(ref, out, sizeof(ref)) == 0);
    CHECK(run(three, 3, 512, 100 * MS) == N && memcmp(ref, out, sizeof(ref)) == 0);

    // an event that is too old, and too many events: no crash, nothing lost
    CHECK(run(three, 3, 2048, 1200 * MS) == N);
    int many[60];
    for (int i = 0; i < 60; i++) {
        many[i] = (300 + 20 * i) * MS;
    }
    CHECK(run(many, 60, 2048, 0) == N);

    // nothing was written outside the memory of the filter
    for (int i = 0; i < 1000; i++) {
        CHECK(guarded[i] == 0x5A5A && mem[CLICK_MEM + i] == 0x5A5A);
    }

    printf(fails ? "click_filter: %d FAIL\n" : "click_filter: OK\n", fails);
    return fails ? 1 : 0;
}

// Host test of the recording gain with a peak limiter.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rec_gain.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

#define N 16000     // 1 s

static void sine(int16_t *b, int n, double amp)
{
    for (int i = 0; i < n; i++) {
        b[i] = (int16_t)lrint(amp * sin(2 * M_PI * 200 * i / 16000.0));
    }
}

static int peak(const int16_t *b, int n)
{
    int p = 0;
    for (int i = 0; i < n; i++) {
        p = abs(b[i]) > p ? abs(b[i]) : p;
    }
    return p;
}

// Share of everything except the original 200 Hz tone (n = whole periods).
static double distortion(const int16_t *b, int n)
{
    double re = 0, im = 0, all = 0;
    for (int i = 0; i < n; i++) {
        double w = 2 * M_PI * 200 * i / 16000.0;
        re += b[i] * cos(w);
        im += b[i] * sin(w);
        all += (double)b[i] * b[i];
    }
    double tone = 2 * (re * re + im * im) / n;
    return sqrt((all - tone) / tone);
}

int main(void)
{
    static int16_t a[N], b[N], c[N];
    rec_gain_t g;

    // 0 dB = data unchanged, including the extreme values
    for (int i = 0; i < N; i++) {
        a[i] = (int16_t)(rand() & 0xFFFF);
    }
    a[0] = -32768;
    a[1] = 32767;
    memcpy(b, a, sizeof(a));
    rec_gain_init(&g, 0);
    rec_gain_apply(&g, b, N);
    CHECK(memcmp(a, b, sizeof(a)) == 0);

    // level rises by the given dB, the shape stays
    static const int dbs[] = { 1, 12, 15, 24 };
    for (size_t k = 0; k < sizeof(dbs) / sizeof(dbs[0]); k++) {
        double f = pow(10.0, dbs[k] / 20.0);
        sine(a, N, 200);
        memcpy(b, a, sizeof(a));
        rec_gain_init(&g, dbs[k]);
        rec_gain_apply(&g, b, N);
        int worst = 0;
        for (int i = 0; i < N; i++) {
            int d = abs(b[i] - (int)lrint(a[i] * f));
            worst = d > worst ? d : worst;
        }
        CHECK(worst <= 1);
    }

    // no input exceeds the ceiling
    for (int i = 0; i < N; i++) {
        b[i] = (int16_t)(rand() & 0xFFFF);
    }
    b[0] = -32768;
    rec_gain_init(&g, 24);
    rec_gain_apply(&g, b, N);
    CHECK(peak(b, N) <= REC_GAIN_CEIL);

    // loud speech: at the ceiling but not clipped (hard clipping would distort by 30 %)
    sine(b, N, 9000);
    rec_gain_init(&g, 15);
    rec_gain_apply(&g, b, N);
    CHECK(peak(b + N / 2, N / 2) <= REC_GAIN_CEIL && peak(b + N / 2, N / 2) > REC_GAIN_CEIL * 9 / 10);
    CHECK(distortion(b + N / 2, N / 2) < 0.02);

    // a click at the start ducks speech only briefly: full gain is back after 300 ms
    sine(a, N, 200);
    memcpy(b, a, sizeof(a));
    for (int i = 0; i < 80; i++) {
        b[i] = (i & 1) ? 32767 : -32768;
    }
    rec_gain_init(&g, 15);
    rec_gain_apply(&g, b, N);
    CHECK(peak(b, 80) <= REC_GAIN_CEIL);
    CHECK(peak(b + 160, 80) < 1000);                 // still ducked right after it
    CHECK(abs(peak(b + 4880, 3200) - 1125) <= 2);    // 200 * 5,623

    // block by block gives the same result as all at once
    for (int i = 0; i < N; i++) {
        a[i] = (int16_t)((rand() & 0x3FFF) - 0x2000);
    }
    memcpy(b, a, sizeof(a));
    memcpy(c, a, sizeof(a));
    rec_gain_init(&g, 15);
    rec_gain_apply(&g, b, N);
    rec_gain_init(&g, 15);
    for (int i = 0; i < N; ) {
        int n = (i % 7) * 100 + 1;
        n = n > N - i ? N - i : n;
        rec_gain_apply(&g, c + i, (size_t)n);
        i += n;
    }
    CHECK(memcmp(b, c, sizeof(b)) == 0);

    printf(fails ? "rec_gain: %d FAIL\n" : "rec_gain: OK\n", fails);
    return fails ? 1 : 0;
}

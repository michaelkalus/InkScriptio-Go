// rec_gain - recording gain with a peak limiter (pure logic).
//
// Quiet speech reaches only about -46 dBFS, which is hard to listen to and less
// reliable to transcribe. The gain is applied after the ADC, so it raises room
// noise as well.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define REC_GAIN_CEIL  16384    // output ceiling (-6 dBFS)

typedef struct {
    float gain;     // 1 = unchanged (limiter is off)
    float env;      // input envelope, holds the reduction after a peak
} rec_gain_t;

void rec_gain_init(rec_gain_t *g, int db);

// Amplifies n samples in place. State carries over between blocks.
void rec_gain_apply(rec_gain_t *g, int16_t *pcm, size_t n);

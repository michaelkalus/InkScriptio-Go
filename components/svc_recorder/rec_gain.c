#include "rec_gain.h"

#include <math.h>

#define ENV_DECAY  0.99922f     // envelope decay per sample: 80 ms at 16 kHz

void rec_gain_init(rec_gain_t *g, int db)
{
    g->gain = db > 0 ? powf(10.0f, (float)db / 20.0f) : 1.0f;
    g->env = 0.0f;
}

void rec_gain_apply(rec_gain_t *g, int16_t *pcm, size_t n)
{
    if (g->gain <= 1.0f) {
        return;
    }
    const float knee = REC_GAIN_CEIL / g->gain;     // above this the gain is reduced
    float env = g->env;
    for (size_t i = 0; i < n; i++) {
        float x = pcm[i];
        float a = fabsf(x);
        env *= ENV_DECAY;
        if (a > env) {
            env = a;
        }
        float y = x * (env > knee ? REC_GAIN_CEIL / env : g->gain);
        pcm[i] = (int16_t)(y >= 0.0f ? y + 0.5f : y - 0.5f);
    }
    g->env = env;
}

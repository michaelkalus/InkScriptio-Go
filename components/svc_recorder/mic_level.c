#include "mic_level.h"

#include <math.h>
#include <string.h>

static int to_db(float v)
{
    if (v < 1.0f) {
        return MIC_DB_MIN;
    }
    int db = (int)lroundf(20.0f * log10f(v / 32768.0f));
    return db < MIC_DB_MIN ? MIC_DB_MIN : (db > 0 ? 0 : db);
}

void mic_level_measure(const int16_t *pcm, size_t n, int *peak_db, int *rms_db)
{
    *peak_db = MIC_DB_MIN;
    *rms_db = MIC_DB_MIN;
    if (n == 0) {
        return;
    }
    int64_t sum = 0, sq = 0;
    int peak = 0;
    for (size_t i = 0; i < n; i++) {
        int v = pcm[i];
        sum += v;
        sq += (int64_t)v * v;
        int a = v < 0 ? -v : v;
        if (a > peak) {
            peak = a;
        }
    }
    float mean = (float)sum / (float)n;
    float var = (float)sq / (float)n - mean * mean;
    *peak_db = to_db((float)peak);
    *rms_db = to_db(var > 0.0f ? sqrtf(var) : 0.0f);
}

void mic_monitor_init(mic_monitor_t *m)
{
    memset(m, 0, sizeof(*m));
    m->hold_db = MIC_DB_MIN;
    memset(m->speech, 1, sizeof(m->speech));
}

void mic_monitor_ignore(mic_monitor_t *m)
{
    for (int i = 1; i <= MIC_IGNORE_BACK; i++) {
        m->speech[(m->speech_pos + MIC_RATE_BLOCKS - i) % MIC_RATE_BLOCKS] = 1;
    }
    m->ignore = MIC_IGNORE_AHEAD;
}

bool mic_monitor_feed(mic_monitor_t *m, int peak_db, int rms_db, int ms)
{
    // Znacka spicky
    m->hold_ms += ms;
    if (peak_db >= m->hold_db || m->hold_ms >= MIC_PEAK_HOLD_MS) {
        m->hold_db = peak_db;
        m->hold_ms = 0;
    }

    // Prebuzeni: jedno bouchnuti do stolu nevadi, opakovane ano.
    if (m->loud_blocks > 0) {
        m->loud_window_ms += ms;
        if (m->loud_window_ms > MIC_LOUD_WINDOW_MS) {
            m->loud_blocks = 0;
        }
    }
    if (m->loud_hold_ms > 0) {
        m->loud_hold_ms -= ms;
    }
    if (peak_db >= MIC_LOUD_DB) {
        if (m->loud_blocks++ == 0) {
            m->loud_window_ms = 0;
        }
        if (m->loud_blocks >= MIC_LOUD_BLOCKS) {
            m->loud_hold_ms = MIC_LOUD_HOLD_MS;
        }
    }

    bool speech = rms_db >= MIC_SPEECH_DB && m->ignore == 0;
    if (m->ignore > 0) {
        m->ignore--;
    }
    m->speech[m->speech_pos] = speech ? (int8_t)peak_db : 1;
    m->speech_pos = (m->speech_pos + 1) % MIC_RATE_BLOCKS;

    // Ticho
    bool was_long = m->silent_ms >= MIC_SILENCE_MS;
    if (rms_db >= MIC_SILENCE_DB) {
        m->silent_ms = 0;
    } else if (!was_long) {
        m->silent_ms += ms;
    }
    bool silent = m->silent_ms >= MIC_SILENCE_SHOW_MS;

    m->warn = silent ? MIC_WARN_SILENCE : (m->loud_hold_ms > 0 ? MIC_WARN_LOUD : MIC_WARN_NONE);
    return m->silent_ms >= MIC_SILENCE_MS && !was_long;
}

mic_rate_t mic_monitor_rate(const mic_monitor_t *m)
{
    int n = 0, strong = 0;
    for (int i = 0; i < MIC_RATE_BLOCKS; i++) {
        if (m->speech[i] > 0) {
            continue;
        }
        n++;
        if (m->speech[i] >= MIC_RATE_WEAK_DB) {
            strong++;
        }
    }
    if (n < MIC_RATE_MIN) {
        return MIC_RATE_NONE;
    }
    // 80. percentil >= mez <=> vic nez 20 % bloku je nad mezi.
    return strong * 5 > n ? MIC_RATE_GOOD : MIC_RATE_WEAK;
}

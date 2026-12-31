// job_index - cisty parser nazvu fronty "<prefix>NNNN.wav" (4 cislice).
// Bez ESP-IDF zavislosti (host-testovatelne).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Vraci index (>=0) kdyz name == prefix + presne 4 cislice + ".wav"
// (case-insensitive). Jinak -1.
int job_index_parse(const char *name, const char *prefix);

// Slot of a recording = kind * JOB_PER_KIND + number (rec_ = 0, task_ = 1).
#define JOB_PER_KIND 10000
#define JOB_SLOTS    (2 * JOB_PER_KIND)

// Slot at position pos (0..JOB_SLOTS-1) of a newest-first walk: rec_ from the
// highest number, then task_ (only older firmware creates those). Independent of
// the clock, which may be wrong without WiFi.
static inline int job_slot_order(int pos)
{
    return (pos / JOB_PER_KIND) * JOB_PER_KIND + (JOB_PER_KIND - 1 - pos % JOB_PER_KIND);
}

#ifdef __cplusplus
}
#endif

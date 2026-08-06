// job_index - cisty parser nazvu fronty "<prefix>NNNN.wav" (4 cislice).
// Bez ESP-IDF zavislosti (host-testovatelne).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Vraci index (>=0) kdyz name == prefix + presne 4 cislice + ".wav"
// (case-insensitive). Jinak -1.
int job_index_parse(const char *name, const char *prefix);

#ifdef __cplusplus
}
#endif

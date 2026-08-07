// job_sched - cista logika bounded scheduleru pro svc_jobs (parse/serialize .job,
// backoff, due-pick). Bez ESP-IDF zavislosti (host-testovatelne, jako job_index).
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Parse obsahu .job ("job=<id>\nattempts=<n>\n"). Vzdy nastavi vystupy:
// job_id_out="" a *attempts_out=0 jako default. Neznamy klic se ignoruje,
// duplicitni klic -> posledni vyhrava, trailing \r/mezera/tab se orizne.
// job_id delsi nez (id_len-1) => truncate = malformed (job_id_out="", vraci false).
// attempts se parsuje dekadicky a clampuje do [0, attempts_cap]; necislo/zaporne -> 0.
// Vraci true kdyz byl rozpoznan aspon jeden platny klic, jinak false.
bool job_state_parse(const char *buf, char *job_id_out, size_t id_len,
                     int attempts_cap, int *attempts_out);

// Serializace do out ve tvaru "job=<id>\nattempts=<n>\n" (id prazdne kdyz NULL).
// Vraci delku (bez NUL), nebo -1 kdyz se nevesla do out_len.
int job_state_serialize(const char *job_id, int attempts,
                        char *out, size_t out_len);

#ifdef __cplusplus
}
#endif

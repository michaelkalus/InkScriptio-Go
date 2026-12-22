// job_seq - cista logika perzistentniho monotonniho citace indexu (sec 3.1)
// a kodovani install_id. Bez ESP-IDF (host-testovatelne).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Dalsi index: max(stored, sd_max>=0?sd_max:0) + 1. Nikdy nerecykluje.
// Kontrakt: volajici zajisti stored<=9999 (guard >9999 dela svc_jobs_next_index).
uint32_t seq_next(uint32_t stored, int sd_max);

// 16 bajtu -> 32 lowercase hex + NUL (out musi mit >=33 B).
void install_id_format(const uint8_t bytes[16], char out[33]);

// Jednoznacne recording_id pro server: "rec_0053" + prvnich 8 znaku install_id
// -> "rec_0053-1a2b3c4d". Po smazani NVS i karty se tak cislo 0001 na serveru
// nesplete se starou nahravkou. false = neplatny vstup nebo se nevejde.
bool rid_format(const char *base, const char *install_id, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

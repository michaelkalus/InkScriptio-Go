// job_sched - cista logika bounded scheduleru pro svc_jobs (parse/serialize .job,
// backoff, due-pick). Bez ESP-IDF zavislosti (host-testovatelne, jako job_index).
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Parse obsahu .job ("job=<id>\nattempts=<n>\norigin_fp=<u32>\n"). Vzdy
// nastavi vystupy: job_id_out="" a *attempts_out=0 jako default; origin_fp_out
// (kdyz != NULL) *=0 a has_origin_out (kdyz != NULL) *=false. Neznamy klic se
// ignoruje, duplicitni klic -> posledni vyhrava, trailing \r/mezera/tab se
// orizne. job_id delsi nez (id_len-1) => truncate = malformed (job_id_out="",
// vraci false). attempts se parsuje dekadicky a clampuje do [0, attempts_cap];
// necislo/zaporne -> 0. origin_fp je volitelny klic (NULL-safe out params);
// chybi-li v buf (stary .job pred T3) -> has_origin_out=false, origin_fp_out=0
// (backward-compat). Vraci true kdyz byl rozpoznan aspon jeden platny klic,
// jinak false.
bool job_state_parse(const char *buf, char *job_id_out, size_t id_len,
                     int attempts_cap, int *attempts_out,
                     uint32_t *origin_fp_out, bool *has_origin_out);

// Serializace do out ve tvaru "job=<id>\nattempts=<n>\norigin_fp=<u32>\n"
// (id prazdne kdyz NULL). Vraci delku (bez NUL), nebo -1 kdyz se nevesla do
// out_len.
int job_state_serialize(const char *job_id, int attempts, uint32_t origin_fp,
                        char *out, size_t out_len);

// Exponencialni backoff: base_ms << min(max(n,1)-1, 30), srazeno na cap_ms.
// Clamp exponentu PRED shiftem (zadne UB pri korumpovanem velkem n).
int job_backoff_ms(int attempts, int base_ms, int cap_ms);
// Stejny vzorec pro poll kadenci (server 'processing').
int job_poll_cadence_ms(int poll_iter, int base_ms, int cap_ms);

// true kdyz attempts >= cap.
bool job_should_give_up(int attempts, int cap);

// Kandidat pro vyber: due_us v uptime us; due_us==0 znamena "due now".
typedef struct {
    const char *name;
    int64_t     due_us;
} job_due_entry_t;

// Vyber index nejstarsiho jmenem (strcmp) kandidata s due_us <= now_us.
// Vraci -1 kdyz zadny neni due. Cista funkce (nesaha na cas ani stav).
int job_pick_due(const job_due_entry_t *entries, int n, int64_t now_us);

#ifdef __cplusplus
}
#endif

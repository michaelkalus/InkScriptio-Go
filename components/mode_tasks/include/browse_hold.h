// browse_hold - cista logika sleep-hold generaci pro browse task (T5b, spec
// Lifecycle kolo 3-5). Zamykani resi volajici (mode_tasks, s_browse_lock).
// Vlastnik: begin/end vola JEN sleep_task (pres mode_tasks_prepare_sleep/resume),
// poll vola JEN browse task. ACK je vazany na generaci - stary ACK neprojde.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool     hold;       // browse nesmi brat LVGL lock ani cist SD
    uint32_t sleep_gen;  // ++ pri kazdem begin
    uint32_t ack_gen;    // generace potvrzena browse taskem
} browse_hold_t;

uint32_t browse_hold_begin(browse_hold_t *h);
void     browse_hold_end(browse_hold_t *h);
// Browse task: vraci hold. Kdyz hold a aktualni generace jeste neni potvrzena,
// zapise ji jako potvrzenou a nastavi *need_ack=true (volajici pak da semafor).
// Volat po KAZDEM probuzeni pri parkovani (gen1 timeout -> gen2, kolo 4).
bool     browse_hold_poll(browse_hold_t *h, bool *need_ack);
bool     browse_hold_acked(const browse_hold_t *h, uint32_t gen);

#ifdef __cplusplus
}
#endif

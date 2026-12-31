// svc_portal - stranky nahravek ve web portalu: seznam, hledani, detail,
// stazeni a mazani. Server, prihlaseni a nastaveni drzi svc_wifi.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Prihlasi stranky k portalu. Volat po svc_jobs_init a pred svc_wifi_start, i
// kdyz server prepisu neni nastaveny.
void svc_portal_init(void);

// Access to recorded audio, decided by main: recording, sleep and restart go
// first. Set before svc_wifi_start; without it there is no player.
typedef struct {
    bool (*begin)(void);     // may a WAV be read? if so, atomically marks the transfer as running
    bool (*allowed)(void);   // may the running transfer go on?
    void (*end)(void);       // file closed and lease returned
} svc_portal_media_gate_t;
void svc_portal_set_media_gate(const svc_portal_media_gate_t *gate);

#ifdef __cplusplus
}
#endif

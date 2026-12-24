// svc_portal - stranky nahravek ve web portalu: seznam, hledani, detail,
// stazeni a mazani. Server, prihlaseni a nastaveni drzi svc_wifi.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Prihlasi stranky k portalu. Volat po svc_jobs_init a pred svc_wifi_start, i
// kdyz server prepisu neni nastaveny.
void svc_portal_init(void);

#ifdef __cplusplus
}
#endif

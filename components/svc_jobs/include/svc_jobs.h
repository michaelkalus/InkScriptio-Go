// svc_jobs - sdilena SD fronta prepisu + background worker.
// Prevzato z mode_meeting (behavior-preserving). Pozdeji sdilene i pro
// notes/task rezim. mode_* jen spousti capture a cte stav.
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t svc_jobs_init(void);
bool      svc_jobs_ready(void);
void      svc_jobs_start(void);
void      svc_jobs_notify(void);
void      svc_jobs_set_active(const char *wav_path);
// Vraci dalsi index pro prefix ("rec_"/"task_"). Perzistentni monotonni
// citac v NVS (nikdy nerecykluje, durable per volani). -1 pri preteceni (>9999).
int       svc_jobs_next_index(const char *prefix);
// Stabilni install_id (32 hex + NUL). Init z NVS; chybi -> vygeneruj+uloz.
const char *svc_jobs_install_id(void);

#ifdef __cplusplus
}
#endif

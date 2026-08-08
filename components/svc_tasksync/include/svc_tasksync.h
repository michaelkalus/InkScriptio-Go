// svc_tasksync - sync poznamek/ukolu s externim tasky providerem (Redmine ap.).
// Runtime init (nacteni tasks.txt ze SD) prijde v Task 5; tady jen stub, aby
// komponenta linkovala.
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t svc_tasksync_init(void);

#ifdef __cplusplus
}
#endif

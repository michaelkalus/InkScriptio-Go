// svc_tasksync - sync poznamek/ukolu s externim tasky providerem (Redmine ap.).
// Runtime nacte /sdcard/tasks.txt, naparsuje (tasksync_cfg_parse) a spocita
// fingerprint konfigurace (task_fp) do NVS - baseline pro detekci zmeny
// konfigurace (invalidace .snd markeru prijde v Plan 3/T4).
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "tasksync_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

// Nacte a naparsuje /sdcard/tasks.txt, spocita+ulozi task_fp do NVS
// (first-boot policy - viz svc_tasksync.c). Nekriticke: vraci ESP_OK i kdyz
// tasks.txt chybi nebo je nevalidni (jen vypne sync).
esp_err_t svc_tasksync_init(void);

// True kdyz je nactena konfigurace validni (sync je mozny).
bool svc_tasksync_cfg_valid(void);

// Nactena konfigurace (platna jen kdyz svc_tasksync_cfg_valid() == true).
const tasksync_cfg_t *svc_tasksync_cfg(void);

#ifdef __cplusplus
}
#endif

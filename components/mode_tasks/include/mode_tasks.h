// mode_tasks - on-device browse UI (MENU / LIST / DETAIL) nad svc_jobs
// accessory (T5b). Vlastni task: veskera SD a LVGL prace mimo button callback.
// Spec: docs/superpowers/specs/2026-08-10-faze-t5b-browse-ui-design.md
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "hal_input.h"
#include "app_mode.h"

#ifdef __cplusplus
extern "C" {
#endif

// Po ui_init, pred hal_input_buttons_init. initial_mode = rezim z NVS.
esp_err_t mode_tasks_init(app_mode_t initial_mode);

// Z on_button (button task kontext): jen zaradi A/B-click, A-double do fronty
// a notifikuje task. false = fronta plna / task nebezi (event zahozen).
bool mode_tasks_post(hal_btn_t btn, hal_btn_evt_t evt);

// Po USPESNEM NVS commitu rezimu (B-double). Latched, posledni vyhrava. Task
// aktualizuje titulek rezimu a pripadne seznam. false = task nebezi (volajici
// si titulek aktualizuje sam).
bool mode_tasks_set_mode(app_mode_t mode);

// A-long start nahravky: navrat na HOME (latched, neztrati se).
void mode_tasks_post_go_home(void);

// Deep sleep hold - vola VYHRADNE sleep_task. true = browse task potvrdil hold
// teto generace (nedrzi LVGL lock, necte SD). false = timeout -> volajici MUSI
// mode_tasks_resume().
bool mode_tasks_prepare_sleep(uint32_t timeout_ms);
void mode_tasks_resume(void);

// Commitnuta navigace je MENU/LIST/DETAIL (ne HOME).
bool mode_tasks_is_browsing(void);
// Na displeji je obrazovka Portal (adresa, heslo nebo QR kod).
bool mode_tasks_is_info(void);

#ifdef __cplusplus
}
#endif

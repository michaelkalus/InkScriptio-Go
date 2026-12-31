// mode_tasks - on-device browse UI (MENU / LIST / DETAIL) nad svc_jobs
// accessory (T5b). Vlastni task: veskera SD a LVGL prace mimo button callback.
// Spec: docs/superpowers/specs/2026-08-10-faze-t5b-browse-ui-design.md
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "hal_input.h"

#ifdef __cplusplus
extern "C" {
#endif

// Po svc_types_boot a ui_init, pred hal_input_buttons_init.
// left_handed = display orientation, it decides which side button is up and which down.
esp_err_t mode_tasks_init(bool left_handed);

// Z on_button (button task kontext): jen zaradi kliky a A-double do fronty
// a notifikuje task. false = fronta plna / task nebezi (event zahozen).
bool mode_tasks_post(hal_btn_t btn, hal_btn_evt_t evt);

// After svc_types_next. The task reads the selected type and updates the title
// and the list. false = the task is not running (the caller updates the title).
bool mode_tasks_type_changed(void);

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

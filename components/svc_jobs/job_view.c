#include "job_view.h"

job_ui_state_t job_ui_state(bool has_txt, bool txt_off, bool inf_bad, bool has_err,
                            err_parse_result_t pr, err_disposition_t disp)
{
    if (has_txt) {
        return JOB_UI_DONE;
    }
    if (txt_off || inf_bad) {
        return JOB_UI_NO_TXT;
    }
    if (has_err && pr == ERR_PARSE_STRUCTURED && disp == ERR_DISPOSITION_ON_WEB) {
        return JOB_UI_ON_WEB;
    }
    if (has_err && pr == ERR_PARSE_STRUCTURED &&
        (disp == ERR_DISPOSITION_PARKED || disp == ERR_DISPOSITION_COOLING)) {
        return JOB_UI_ERROR;
    }
    return JOB_UI_PENDING;
}

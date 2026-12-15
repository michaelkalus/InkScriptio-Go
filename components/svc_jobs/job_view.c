#include "job_view.h"

job_ui_state_t job_ui_state(bool has_txt, bool has_err,
                            err_parse_result_t pr, err_disposition_t disp)
{
    if (has_txt) {
        return JOB_UI_DONE;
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

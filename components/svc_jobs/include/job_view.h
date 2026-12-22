// job_view - ciste jadro klasifikace UI stavu polozky (stavy dle spec v3
// sec.3 + ON_WEB). Bez ESP-IDF zavislosti (host-testovatelne jako job_index/err_state).
// IO (stat .txt/.err, parse) resi svc_jobs_item_state v svc_jobs.c.
#pragma once

#include <stdbool.h>
#include "err_state.h"

#ifdef __cplusplus
extern "C" {
#endif

// UI stavy polozky (spec v3 sec.3):
//   PENDING = prepis ceka (zadny .txt ani aktivni .err)
//   ERROR   = chyba prepisu (aktivni STRUCTURED .err - PARKED/COOLING)
//   DONE    = prepis hotov (.txt existuje)
//   ON_WEB  = vyrizeno, prepis je jen na webu (409 duplicate)
//   NO_TXT  = bez prepisu a sam se neodesle (prepis zamerne smazany, nebo
//             poskozeny .inf, takze se to nevi)
typedef enum {
    JOB_UI_PENDING = 0,
    JOB_UI_ERROR   = 1,
    JOB_UI_DONE    = 2,
    JOB_UI_ON_WEB  = 3,
    JOB_UI_NO_TXT  = 4,
} job_ui_state_t;

// Klasifikace ze zjisteneho stavu souboru. Poradi:
//   1) has_txt -> DONE (.txt vyhrava i pri existujicim .err)
//   2) txt_off (.inf ma txt=off) nebo inf_bad (.inf necitelny) -> NO_TXT
//   3) has_err && pr==STRUCTURED && disp in {PARKED,COOLING} -> ERROR
//      has_err && pr==STRUCTURED && disp==ON_WEB -> ON_WEB
//   4) jinak -> PENDING (zadny .err; RETRY; LEGACY/MALFORMED = konzervativne retry)
// pr/disp jsou relevantni jen kdyz has_err (jinak ignorovany).
job_ui_state_t job_ui_state(bool has_txt, bool txt_off, bool inf_bad, bool has_err,
                            err_parse_result_t pr, err_disposition_t disp);

#ifdef __cplusplus
}
#endif

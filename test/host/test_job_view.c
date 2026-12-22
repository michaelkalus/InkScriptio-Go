// Host test ciste klasifikace 3 UI stavu polozky (job_view).
#include <assert.h>
#include <stdio.h>
#include "job_view.h"
#include "err_state.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

// Poznamka: .job NENI vstup job_ui_state (scheduler ho resi zvlast v
// step_one, spec v3 sec.3 definuje UI stav jen z .txt + aktivni .err).
static const err_disposition_t ALL_DISP[] = {
    ERR_DISPOSITION_PARKED, ERR_DISPOSITION_COOLING, ERR_DISPOSITION_RETRY,
};
static const err_parse_result_t ALL_PR[] = {
    ERR_PARSE_STRUCTURED, ERR_PARSE_LEGACY, ERR_PARSE_MALFORMED,
};

int main(void)
{
    // Pravidlo 1: has_txt -> DONE, bez ohledu na .err/pr/disp (i vsechny kombinace).
    for (int p = 0; p < 3; p++) {
        for (int d = 0; d < 3; d++) {
            CHECK(job_ui_state(true, false, false, false, ALL_PR[p], ALL_DISP[d]) == JOB_UI_DONE);
            CHECK(job_ui_state(true, false, false, true, ALL_PR[p], ALL_DISP[d]) == JOB_UI_DONE);
        }
    }

    // Pravidlo 3 (fallthrough): zadny .txt ani .err -> PENDING (pr/disp ignorovany).
    for (int p = 0; p < 3; p++) {
        for (int d = 0; d < 3; d++) {
            CHECK(job_ui_state(false, false, false, false, ALL_PR[p], ALL_DISP[d]) == JOB_UI_PENDING);
        }
    }

    // Pravidlo 2: has_err && STRUCTURED && (PARKED|COOLING) -> ERROR.
    CHECK(job_ui_state(false, false, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_PARKED) == JOB_UI_ERROR);
    CHECK(job_ui_state(false, false, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_COOLING) == JOB_UI_ERROR);
    // STRUCTURED + RETRY -> polozka se znovu zpracuje -> PENDING.
    CHECK(job_ui_state(false, false, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_RETRY) == JOB_UI_PENDING);
    // LEGACY / MALFORMED .err -> konzervativne PENDING, bez ohledu na disp.
    for (int d = 0; d < 3; d++) {
        CHECK(job_ui_state(false, false, false, true, ERR_PARSE_LEGACY, ALL_DISP[d]) == JOB_UI_PENDING);
        CHECK(job_ui_state(false, false, false, true, ERR_PARSE_MALFORMED, ALL_DISP[d]) == JOB_UI_PENDING);
    }

    // Vyrizeno na webu: vlastni stav, .txt ma ale prednost.
    CHECK(job_ui_state(false, false, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_ON_WEB) == JOB_UI_ON_WEB);
    CHECK(job_ui_state(true, false, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_ON_WEB) == JOB_UI_DONE);
    CHECK(job_ui_state(false, false, false, true, ERR_PARSE_MALFORMED, ERR_DISPOSITION_ON_WEB) == JOB_UI_PENDING);
    CHECK(job_ui_state(false, false, false, false, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_ON_WEB) == JOB_UI_PENDING);

    // Zamerne smazany prepis nebo necitelny .inf: neodesila se, vlastni stav
    // (i pri existujicim .err); hotovy .txt ma prednost.
    CHECK(job_ui_state(false, true, false, false, ERR_PARSE_LEGACY, ERR_DISPOSITION_RETRY) == JOB_UI_NO_TXT);
    CHECK(job_ui_state(false, false, true, false, ERR_PARSE_LEGACY, ERR_DISPOSITION_RETRY) == JOB_UI_NO_TXT);
    CHECK(job_ui_state(false, true, false, true, ERR_PARSE_STRUCTURED, ERR_DISPOSITION_PARKED) == JOB_UI_NO_TXT);
    CHECK(job_ui_state(true, true, true, false, ERR_PARSE_LEGACY, ERR_DISPOSITION_RETRY) == JOB_UI_DONE);

    printf("test_job_view: %s\n", fails == 0 ? "OK" : "FAIL");
    return fails == 0 ? 0 : 1;
}

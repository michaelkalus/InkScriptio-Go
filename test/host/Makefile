# Host testy ciste logiky (bez ESP-IDF) - gcc
CC ?= cc
# gnu11: s c11 schova glibc na Linuxu POSIX funkce (fileno, fsync)
CFLAGS = -std=gnu11 -Wall -Wextra -Werror
INC = -I../../components/svc_jobs/include

JOBIDX_SRC = ../../components/svc_jobs/job_index.c test_job_index.c
SCHED_SRC  = ../../components/svc_jobs/job_sched.c test_job_sched.c
SEQ_SRC = ../../components/svc_jobs/job_seq.c test_job_seq.c
ERRST_SRC = ../../components/svc_jobs/err_state.c test_err_state.c
VIEW_SRC = ../../components/svc_jobs/job_view.c test_job_view.c
HERR_SRC = ../../components/svc_inkscriptio/http_err.c test_http_err.c
HERR_INC = -I../../components/svc_inkscriptio/include
PCFG_SRC = ../../components/svc_inkscriptio/provider_cfg.c test_provider_cfg.c
RESP_SRC = ../../components/svc_inkscriptio/resp_field.c test_resp_field.c
POL_SRC = ../../components/svc_jobs/job_policy.c test_job_policy.c
JSTR_SRC = ../../components/svc_inkscriptio/json_stream.c test_json_stream.c

CFG_SRC = ../../components/svc_tasksync/tasksync_cfg.c ../../components/svc_fsutil/fnv1a.c test_tasksync_cfg.c
CFG_INC = -I../../components/svc_tasksync/include -I../../components/svc_fsutil/include

BROWSE_INC = -I../../components/mode_tasks/include
BUTIL_SRC = ../../components/mode_tasks/browse_util.c test_browse_util.c

BNAV_SRC = ../../components/mode_tasks/browse_nav.c ../../components/mode_tasks/browse_util.c test_browse_nav.c

BHOLD_SRC = ../../components/mode_tasks/browse_hold.c test_browse_hold.c

PORTAL_SRC = ../../components/svc_wifi/portal_html.c test_portal_html.c
PORTAL_INC = -I../../components/svc_wifi/include
FSREPL_SRC = ../../components/svc_fsutil/fs_replace.c test_fs_replace.c
FORMENC_SRC = ../../components/svc_wifi/formenc.c test_formenc.c
SRVFORM_SRC = ../../components/svc_wifi/server_form.c ../../components/svc_wifi/devcfg.c ../../components/svc_inkscriptio/provider_cfg.c test_server_form.c
DEVPASS_SRC = ../../components/svc_wifi/devpass.c test_devpass.c
DEVCFG_SRC = ../../components/svc_wifi/devcfg.c test_devcfg.c
SCREEN_SRC = ../../components/svc_screen/rec_screen.c test_rec_screen.c
ASLEEP_SRC = ../../components/svc_screen/auto_sleep.c test_auto_sleep.c
LIMITS_SRC = ../../components/svc_wifi/dev_limits.c ../../components/svc_wifi/devcfg.c test_dev_limits.c
BATLOG_SRC = ../../components/svc_batlog/batlog_core.c test_batlog_core.c
RESCUE_SRC = ../../components/svc_recorder/wav_rescue.c test_wav_rescue.c
GUARD_SRC = ../../components/svc_batlog/batt_guard.c test_batt_guard.c
PCT_SRC = ../../components/svc_batlog/batt_pct.c test_batt_pct.c
CARD_SRC = ../../components/hal_storage/card_watch.c test_card_watch.c
MIC_SRC = ../../components/svc_recorder/mic_level.c test_mic_level.c
RGAIN_SRC = ../../components/svc_recorder/rec_gain.c test_rec_gain.c
CLICK_SRC = ../../components/svc_recorder/click_filter.c test_click_filter.c
STORE_INC = -I../../components/svc_store/include
STNAME_SRC = ../../components/svc_store/store_name.c test_store_name.c
STINF_SRC = ../../components/svc_store/store_inf.c test_store_inf.c
LEASE_SRC = ../../components/svc_store/rec_lease.c test_rec_lease.c
DELPOL_SRC = ../../components/svc_jobs/del_policy.c ../../components/svc_fsutil/fnv1a.c test_del_policy.c
RTEXT_SRC = ../../components/svc_portal/rec_text.c test_rec_text.c
RANGE_SRC = ../../components/svc_portal/http_range.c test_http_range.c
TICKET_SRC = ../../components/svc_portal/rec_ticket.c test_rec_ticket.c
RCAT_SRC = ../../components/svc_portal/rec_catalog.c test_rec_catalog.c
TYPES_INC = -I../../components/svc_types/include
TCFG_SRC = ../../components/svc_types/types_cfg.c test_types_cfg.c
TFORM_SRC = ../../components/svc_wifi/types_form.c ../../components/svc_wifi/formenc.c ../../components/svc_types/types_cfg.c ../../components/svc_fsutil/fnv1a.c test_types_form.c
TPOL_SRC = ../../components/svc_types/types_policy.c ../../components/svc_types/types_cfg.c test_types_policy.c
I18N_INC = -I../../components/i18n -I../../components/i18n/include
I18N_SRC = ../../components/i18n/i18n.c test_i18n.c
LANG_SRC = ../../components/svc_lang/lang_policy.c ../../components/i18n/i18n.c test_lang_policy.c

run: test_job_index test_job_sched test_job_seq test_http_err test_tasksync_cfg test_err_state test_job_view test_json_stream test_browse_util test_browse_nav test_browse_hold test_portal_html test_devcfg test_formenc test_fs_replace test_provider_cfg test_resp_field test_job_policy test_rec_screen test_auto_sleep test_dev_limits test_batlog_core test_wav_rescue test_batt_guard test_batt_pct test_card_watch test_store_name test_store_inf test_mic_level test_rec_gain test_click_filter test_devpass test_rec_lease test_del_policy test_rec_text test_rec_catalog test_http_range test_rec_ticket test_server_form test_types_cfg test_types_policy test_types_form test_i18n test_lang_policy
	./test_job_index
	./test_job_sched
	./test_job_seq
	./test_http_err
	./test_tasksync_cfg
	./test_err_state
	./test_job_view
	./test_json_stream
	./test_browse_util
	./test_browse_nav
	./test_browse_hold
	./test_portal_html
	./test_devcfg
	./test_formenc
	./test_fs_replace
	./test_provider_cfg
	./test_resp_field
	./test_job_policy
	./test_devpass
	./test_server_form
	python3 test_check_image.py
	bash ./test_make_notices.sh
	python3 test_make_release.py
	./test_rec_screen
	./test_auto_sleep
	./test_dev_limits
	./test_batlog_core
	./test_wav_rescue
	./test_batt_guard
	./test_batt_pct
	./test_card_watch
	./test_mic_level
	./test_rec_gain
	./test_click_filter
	./test_store_name
	./test_store_inf
	./test_rec_lease
	./test_del_policy
	./test_rec_text
	./test_rec_catalog
	./test_http_range
	./test_rec_ticket
	./test_types_cfg
	./test_types_policy
	./test_types_form
	bash ./test_sd_presun.sh
	./test_i18n
	./test_lang_policy
	python3 test_i18n_tool.py
	python3 ../../tools/i18n.py check --complete cs

test_job_index: $(JOBIDX_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(JOBIDX_SRC)

test_job_sched: $(SCHED_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(SCHED_SRC)

test_job_seq: $(SEQ_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(SEQ_SRC)

test_err_state: $(ERRST_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(ERRST_SRC)

test_job_view: $(VIEW_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(VIEW_SRC)

test_json_stream: $(JSTR_SRC)
	$(CC) $(CFLAGS) $(HERR_INC) -o $@ $(JSTR_SRC)

test_resp_field: $(RESP_SRC)
	$(CC) $(CFLAGS) $(HERR_INC) -o $@ $(RESP_SRC)

test_job_policy: $(POL_SRC)
	$(CC) $(CFLAGS) $(INC) $(HERR_INC) -o $@ $(POL_SRC)

test_http_err: $(HERR_SRC)
	$(CC) $(CFLAGS) $(HERR_INC) -o $@ $(HERR_SRC)

test_tasksync_cfg: $(CFG_SRC)
	$(CC) $(CFLAGS) $(CFG_INC) -o $@ $(CFG_SRC)

test_browse_util: $(BUTIL_SRC)
	$(CC) $(CFLAGS) $(BROWSE_INC) -o $@ $(BUTIL_SRC)

test_browse_nav: $(BNAV_SRC)
	$(CC) $(CFLAGS) $(BROWSE_INC) -o $@ $(BNAV_SRC)

test_browse_hold: $(BHOLD_SRC)
	$(CC) $(CFLAGS) $(BROWSE_INC) -o $@ $(BHOLD_SRC)

test_portal_html: $(PORTAL_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) -o $@ $(PORTAL_SRC)

test_devcfg: $(DEVCFG_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) -o $@ $(DEVCFG_SRC)

test_formenc: $(FORMENC_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) -o $@ $(FORMENC_SRC)

test_fs_replace: $(FSREPL_SRC)
	$(CC) $(CFLAGS) $(CFG_INC) -o $@ $(FSREPL_SRC)

test_provider_cfg: $(PCFG_SRC)
	$(CC) $(CFLAGS) $(HERR_INC) -o $@ $(PCFG_SRC)

test_server_form: $(SRVFORM_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) $(HERR_INC) -o $@ $(SRVFORM_SRC)

test_rec_screen: $(SCREEN_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_screen/include -o $@ $(SCREEN_SRC)

test_auto_sleep: $(ASLEEP_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_screen/include -o $@ $(ASLEEP_SRC)

test_dev_limits: $(LIMITS_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) $(I18N_INC) -o $@ $(LIMITS_SRC)

test_batlog_core: $(BATLOG_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_batlog/include -o $@ $(BATLOG_SRC)

test_wav_rescue: $(RESCUE_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_recorder/include -o $@ $(RESCUE_SRC)

test_batt_guard: $(GUARD_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_batlog/include -o $@ $(GUARD_SRC)

test_batt_pct: $(PCT_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_batlog/include -o $@ $(PCT_SRC)

test_card_watch: $(CARD_SRC)
	$(CC) $(CFLAGS) -I../../components/hal_storage/include -o $@ $(CARD_SRC)

test_click_filter: $(CLICK_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_recorder/include -o $@ $(CLICK_SRC) -lm

test_rec_gain: $(RGAIN_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_recorder/include -o $@ $(RGAIN_SRC) -lm

test_mic_level: $(MIC_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_recorder/include -o $@ $(MIC_SRC) -lm

test_store_name: $(STNAME_SRC)
	$(CC) $(CFLAGS) $(STORE_INC) -o $@ $(STNAME_SRC)

test_store_inf: $(STINF_SRC)
	$(CC) $(CFLAGS) $(STORE_INC) -o $@ $(STINF_SRC)

test_devpass: $(DEVPASS_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) -o $@ $(DEVPASS_SRC)

test_rec_lease: $(LEASE_SRC)
	$(CC) $(CFLAGS) $(STORE_INC) -o $@ $(LEASE_SRC)

test_del_policy: $(DELPOL_SRC)
	$(CC) $(CFLAGS) $(INC) $(STORE_INC) $(CFG_INC) -o $@ $(DELPOL_SRC)

test_rec_text: $(RTEXT_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_portal/include -o $@ $(RTEXT_SRC)

test_rec_catalog: $(RCAT_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_portal/include $(STORE_INC) -o $@ $(RCAT_SRC)

test_http_range: $(RANGE_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_portal/include -o $@ $(RANGE_SRC)

test_rec_ticket: $(TICKET_SRC)
	$(CC) $(CFLAGS) -I../../components/svc_portal/include -o $@ $(TICKET_SRC)

test_types_cfg: $(TCFG_SRC)
	$(CC) $(CFLAGS) $(TYPES_INC) -o $@ $(TCFG_SRC)

test_types_form: $(TFORM_SRC)
	$(CC) $(CFLAGS) $(PORTAL_INC) $(TYPES_INC) $(CFG_INC) -o $@ $(TFORM_SRC)

test_types_policy: $(TPOL_SRC)
	$(CC) $(CFLAGS) $(TYPES_INC) -o $@ $(TPOL_SRC)

test_i18n: $(I18N_SRC)
	$(CC) $(CFLAGS) $(I18N_INC) -o $@ $(I18N_SRC)

test_lang_policy: $(LANG_SRC)
	$(CC) $(CFLAGS) $(I18N_INC) -I../../components/svc_lang/include -o $@ $(LANG_SRC)

clean:
	rm -f test_job_index test_job_sched test_job_seq test_http_err test_tasksync_cfg test_err_state test_job_view test_json_stream test_browse_util test_browse_nav test_browse_hold test_portal_html test_devcfg test_formenc test_fs_replace test_provider_cfg test_resp_field test_job_policy test_rec_screen test_auto_sleep test_dev_limits test_batlog_core test_wav_rescue test_batt_guard test_batt_pct test_card_watch test_store_name test_store_inf test_mic_level test_rec_gain test_click_filter test_devpass test_rec_lease test_del_policy test_rec_text test_rec_catalog test_http_range test_rec_ticket test_server_form test_types_cfg test_types_policy test_types_form test_i18n test_lang_policy

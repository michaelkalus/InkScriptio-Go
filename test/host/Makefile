# Host testy ciste logiky (bez ESP-IDF) - gcc
CC ?= cc
CFLAGS = -std=c11 -Wall -Wextra -Werror
INC = -I../../components/svc_jobs/include

JOBIDX_SRC = ../../components/svc_jobs/job_index.c test_job_index.c
SCHED_SRC  = ../../components/svc_jobs/job_sched.c test_job_sched.c
SEQ_SRC = ../../components/svc_jobs/job_seq.c test_job_seq.c
ERRST_SRC = ../../components/svc_jobs/err_state.c test_err_state.c
VIEW_SRC = ../../components/svc_jobs/job_view.c test_job_view.c
HERR_SRC = ../../components/svc_inkscriptio/http_err.c test_http_err.c
HERR_INC = -I../../components/svc_inkscriptio/include
RESP_SRC = ../../components/svc_inkscriptio/resp_field.c test_resp_field.c
POL_SRC = ../../components/svc_jobs/job_policy.c test_job_policy.c
JSTR_SRC = ../../components/svc_inkscriptio/json_stream.c test_json_stream.c

CFG_SRC = ../../components/svc_tasksync/tasksync_cfg.c ../../components/svc_fsutil/fnv1a.c test_tasksync_cfg.c
CFG_INC = -I../../components/svc_tasksync/include -I../../components/svc_fsutil/include

run: test_job_index test_job_sched test_job_seq test_http_err test_tasksync_cfg test_err_state test_job_view test_json_stream test_resp_field test_job_policy
	./test_job_index
	./test_job_sched
	./test_job_seq
	./test_http_err
	./test_tasksync_cfg
	./test_err_state
	./test_job_view
	./test_json_stream
	./test_resp_field
	./test_job_policy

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

clean:
	rm -f test_job_index test_job_sched test_job_seq test_http_err test_tasksync_cfg test_err_state test_job_view test_json_stream test_resp_field test_job_policy

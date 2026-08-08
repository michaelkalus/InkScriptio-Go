# Host testy ciste logiky (bez ESP-IDF) - gcc
CC ?= cc
CFLAGS = -std=c11 -Wall -Wextra -Werror
INC = -I../../components/svc_jobs/include

JOBIDX_SRC = ../../components/svc_jobs/job_index.c test_job_index.c
SCHED_SRC  = ../../components/svc_jobs/job_sched.c test_job_sched.c
SEQ_SRC = ../../components/svc_jobs/job_seq.c test_job_seq.c

run: test_job_index test_job_sched test_job_seq
	./test_job_index
	./test_job_sched
	./test_job_seq

test_job_index: $(JOBIDX_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(JOBIDX_SRC)

test_job_sched: $(SCHED_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(SCHED_SRC)

test_job_seq: $(SEQ_SRC)
	$(CC) $(CFLAGS) $(INC) -o $@ $(SEQ_SRC)

clean:
	rm -f test_job_index test_job_sched test_job_seq

# Host test ciste logiky (bez ESP-IDF) - gcc
CC ?= cc
INC = -I../../components/svc_jobs/include
SRC = ../../components/svc_jobs/job_index.c test_job_index.c

run: test_job_index
	./test_job_index

test_job_index: $(SRC)
	$(CC) -std=c11 -Wall -Wextra -Werror $(INC) -o $@ $(SRC)

clean:
	rm -f test_job_index

idf_component_register(
    SRCS "svc_jobs.c" "job_index.c" "job_sched.c"
    INCLUDE_DIRS "include"
    REQUIRES svc_inkscriptio ui svc_fsutil freertos esp_system
)

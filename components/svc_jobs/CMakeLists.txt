idf_component_register(
    SRCS "svc_jobs.c" "job_index.c" "job_sched.c" "job_seq.c" "err_state.c" "job_view.c" "job_policy.c" "del_policy.c"
    INCLUDE_DIRS "include"
    REQUIRES i18n svc_inkscriptio svc_wifi svc_time ui svc_fsutil svc_store svc_types hal_storage freertos esp_system esp_timer esp_hw_support nvs_flash
)

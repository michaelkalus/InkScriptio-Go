idf_component_register(
    SRCS "svc_batlog.c" "batlog_core.c" "batt_guard.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_timer hal_storage svc_time
)

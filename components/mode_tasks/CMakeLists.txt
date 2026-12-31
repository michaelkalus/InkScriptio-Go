idf_component_register(
    SRCS "mode_tasks.c" "browse_util.c" "browse_nav.c" "browse_hold.c"
    INCLUDE_DIRS "include"
    REQUIRES i18n svc_types hal_input ui svc_jobs svc_wifi freertos esp_app_format
)

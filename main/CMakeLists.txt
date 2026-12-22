idf_component_register(
    SRCS "main.c" "board_desc.c"
    INCLUDE_DIRS "."
    REQUIRES app_mode mode_tasks hal_display hal_i2c hal_input hal_power hal_storage hal_audio svc_recorder svc_wifi svc_inkscriptio svc_jobs svc_tasksync svc_time ui nvs_flash svc_fsutil esp_app_format
)

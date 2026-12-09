idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES hal_display hal_i2c hal_input hal_power hal_storage hal_audio svc_recorder svc_wifi svc_inkscriptio svc_jobs svc_tasksync svc_time svc_fsutil ui nvs_flash
)

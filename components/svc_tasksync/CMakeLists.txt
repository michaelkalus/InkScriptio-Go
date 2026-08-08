idf_component_register(SRCS "tasksync_cfg.c" "svc_tasksync.c"
                       INCLUDE_DIRS "include"
                       REQUIRES svc_fsutil nvs_flash hal_storage)

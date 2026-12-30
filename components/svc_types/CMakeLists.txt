idf_component_register(
    SRCS "types_cfg.c" "types_policy.c" "svc_types.c"
    INCLUDE_DIRS "include"
    REQUIRES svc_store
    PRIV_REQUIRES i18n svc_fsutil hal_storage nvs_flash heap
)

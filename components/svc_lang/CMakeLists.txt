idf_component_register(
    SRCS "svc_lang.c" "lang_policy.c"
    INCLUDE_DIRS "include"
    REQUIRES i18n
    PRIV_REQUIRES nvs_flash esp_partition
)

idf_component_register(
    SRCS "svc_inkscriptio.c" "http_err.c" "json_stream.c" "provider_cfg.c" "resp_field.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client json mbedtls svc_fsutil svc_time
    PRIV_REQUIRES esp-tls nvs_flash esp_timer
)

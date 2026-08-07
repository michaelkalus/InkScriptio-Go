idf_component_register(
    SRCS "svc_inkscriptio.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client json mbedtls svc_fsutil svc_time
)

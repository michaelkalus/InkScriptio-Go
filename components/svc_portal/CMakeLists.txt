idf_component_register(
    SRCS "rec_text.c" "rec_catalog.c" "http_range.c" "rec_ticket.c" "audio_srv.c" "svc_portal.c"
    INCLUDE_DIRS "include"
    REQUIRES i18n svc_store svc_types svc_jobs svc_wifi esp_http_server esp_timer heap mbedtls lwip esp_hw_support
)

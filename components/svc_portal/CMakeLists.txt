idf_component_register(
    SRCS "rec_text.c" "rec_catalog.c" "svc_portal.c"
    INCLUDE_DIRS "include"
    REQUIRES svc_store svc_types svc_jobs svc_wifi esp_http_server esp_timer heap
)

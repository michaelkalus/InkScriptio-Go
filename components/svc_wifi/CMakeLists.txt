idf_component_register(
    SRCS "svc_wifi.c" "portal_html.c" "devcfg.c" "formenc.c" "devpass.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_http_server esp_netif esp_event nvs_flash mbedtls svc_fsutil lwip esp_app_format bootloader_support
)

idf_component_register(
    SRCS "svc_wifi.c" "portal_html.c" "portal_page.c" "devcfg.c" "formenc.c" "devpass.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_http_server esp_netif esp_event nvs_flash mbedtls svc_fsutil lwip bootloader_support
)

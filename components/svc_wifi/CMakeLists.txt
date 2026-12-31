idf_component_register(
    SRCS "svc_wifi.c" "portal_html.c" "portal_page.c" "devcfg.c" "dev_limits.c" "formenc.c" "devpass.c" "server_form.c" "types_form.c"
    INCLUDE_DIRS "include"
    REQUIRES i18n esp_wifi esp_http_server esp_netif esp_event nvs_flash mbedtls svc_fsutil svc_types lwip esp_app_format
    PRIV_REQUIRES svc_lang svc_inkscriptio bootloader_support esp_timer
)

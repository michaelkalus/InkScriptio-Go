idf_component_register(
    SRCS "svc_wifi.c" "portal_html.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_http_server esp_netif esp_event nvs_flash mbedtls lwip
)

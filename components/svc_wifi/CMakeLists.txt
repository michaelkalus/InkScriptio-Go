idf_component_register(
    SRCS "svc_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_http_server esp_netif esp_event nvs_flash mbedtls
)

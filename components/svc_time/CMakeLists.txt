idf_component_register(
    SRCS "svc_time.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_netif lwip
)

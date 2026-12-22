idf_component_register(
    SRCS "hal_storage.c" "card_watch.c"
    INCLUDE_DIRS "include"
    REQUIRES fatfs sdmmc esp_driver_sdmmc nvs_flash
)

idf_component_register(
    SRCS "hal_audio.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_driver_i2s hal_i2c esp_codec_dev
)

idf_component_register(
    SRCS "ui.c" "ui_logo.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_display esp_lvgl_port lvgl
)

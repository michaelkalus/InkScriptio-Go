idf_component_register(
    SRCS "ui.c" "ui_logo.c" "ui_browse.c" "fonts/ui_font_text_14.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_display esp_lvgl_port lvgl
)
# lv_font_conv vystup includuje "lvgl/lvgl.h", pokud neni definovano toto makro
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)

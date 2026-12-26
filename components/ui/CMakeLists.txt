idf_component_register(
    SRCS "ui.c" "ui_theme.c" "ui_logo.c" "ui_browse.c"
         "fonts/go_font_text_14.c" "fonts/go_font_title_18.c"
         "fonts/go_font_mono_14.c" "fonts/go_font_timer_40.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_display esp_lvgl_port lvgl i18n
)
# lv_font_conv vystup includuje "lvgl/lvgl.h", pokud neni definovano toto makro
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)

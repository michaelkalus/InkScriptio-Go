idf_component_register(
    SRCS "svc_screen.c" "rec_screen.c" "auto_sleep.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_display
    PRIV_REQUIRES esp_timer
)

idf_component_register(
    SRCS "svc_recorder.c" "wav_rescue.c" "mic_level.c" "rec_gain.c" "click_filter.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_audio esp_timer
)

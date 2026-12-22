idf_component_register(
    SRCS "svc_recorder.c" "wav_rescue.c"
    INCLUDE_DIRS "include"
    REQUIRES hal_audio
)

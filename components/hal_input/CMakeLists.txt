idf_component_register(
    SRCS "hal_input.c"
    INCLUDE_DIRS "include"
    REQUIRES driver hal_i2c button
)

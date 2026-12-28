# SoundKit as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude.
idf_component_register(
    SRCS "src/resample.c" "src/drift.c" "src/effects.c" "src/denoise.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES pthread
)

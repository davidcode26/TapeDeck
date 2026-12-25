# SoundKit as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude.
idf_component_register(
    SRCS "src/scape.c" "src/scape_cover.c" "src/synth.c" "src/surf.c" "src/rain.c" "src/brook.c"
         "src/resample.c" "src/drift.c" "src/effects.c" "src/denoise.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES pthread
)

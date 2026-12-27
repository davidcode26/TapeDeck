# SongParts as an ESP-IDF component. Anywhere else: compile src/*.c and AudioPrints' src/tones.c and src/print.c, with both include folders and -lm.
idf_component_register(
    SRCS "src/songparts.c" "src/cuts.c" "src/letters.c" "src/spectrum.c" "src/record.c"
    INCLUDE_DIRS "include"
    REQUIRES audioprints
)

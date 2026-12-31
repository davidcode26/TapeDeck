# MusicWeb as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude and the includes of WebText and AudioFiles.
idf_component_register(
    SRCS "src/air.c" "src/hls.c" "src/stations.c" "src/station_list.c" "src/lyrics_find.c" "src/art_find.c"
    INCLUDE_DIRS "include"
    REQUIRES webtext audiofiles
)

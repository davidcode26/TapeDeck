# SoundCategories as an ESP-IDF component. Anywhere else: compile src/*.c with SongParts' src/record.c and SongID's src/song_id.c, the three include folders and -lm.
idf_component_register(
    SRCS "src/tags.c" "src/tags_data.c" "src/says.c" "src/clusters.c"
    INCLUDE_DIRS "include"
    REQUIRES songparts songid
)

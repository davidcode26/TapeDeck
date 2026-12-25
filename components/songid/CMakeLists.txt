# SongID as an ESP-IDF component. Anywhere else: compile src/song_id.c with -Iinclude.
idf_component_register(
    SRCS "src/song_id.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_hw_support
)

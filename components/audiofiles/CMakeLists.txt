# AudioFiles as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude.
idf_component_register(
    SRCS "src/bigfile.c" "src/wav_file.c" "src/flac_file.c" "src/m4a_writer.c" "src/ogg_opus_writer.c" "src/mp3_writer.c"
         "src/mp3_file.c" "src/asf_file.c" "src/media_read.c" "src/tag_edit.c" "src/chan_mix.c" "src/pcm_conv.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES fatfs heap
)

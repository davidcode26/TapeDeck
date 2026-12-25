# AudioPrints as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude and -lm.
idf_component_register(
    SRCS "src/tones.c" "src/print.c" "src/rough.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES heap log freertos soc
)

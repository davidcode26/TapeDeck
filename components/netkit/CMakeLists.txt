# NetKit as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude; net_hold.c needs POSIX threads.
idf_component_register(
    SRCS "src/seal.c" "src/wake.c" "src/net_hold.c" "src/net_brain.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES pthread
)

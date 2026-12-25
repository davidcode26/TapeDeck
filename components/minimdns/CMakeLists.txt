# MiniMDNS as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude; it needs BSD sockets.
idf_component_register(
    SRCS "src/mdns_ask.c" "src/mdns_say.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES lwip
)

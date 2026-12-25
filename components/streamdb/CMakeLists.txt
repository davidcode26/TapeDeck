# StreamDB as an ESP-IDF component. Anywhere else: compile src/flow.c with -Iinclude.
idf_component_register(
    SRCS "src/flow.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES heap
)

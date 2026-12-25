# WebText as an ESP-IDF component. Anywhere else: compile src/webtext.c with -Iinclude.
idf_component_register(
    SRCS "src/webtext.c"
    INCLUDE_DIRS "include"
)

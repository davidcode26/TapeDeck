# WMA as an ESP-IDF component. Anywhere else: compile src/*.c with -Iinclude.
idf_component_register(SRCS "src/wma_dec.c" INCLUDE_DIRS "include" PRIV_REQUIRES heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# PlatformIO treats src/ as the ESP-IDF "main" component.
file(GLOB_RECURSE TAPEDECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/*.c)

idf_component_register(
    SRCS ${TAPEDECK_SOURCES}
    INCLUDE_DIRS "."
    # No REQUIRES: as the main component it may use every component, incl. managed ones.
)

# app/disk.c times the card
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=sdmmc_read_sectors" "-Wl,--wrap=sdmmc_write_sectors" "-Wl,--wrap=ff_mutex_take")

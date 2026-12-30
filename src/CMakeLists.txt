# PlatformIO treats src/ as the ESP-IDF "main" component.
file(GLOB_RECURSE TAPEDECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
# test/perf: only the firmware built with TD_PERF calls it (env:perf), the others leave it out when they link
list(APPEND TAPEDECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../test/perf/perf.c ${CMAKE_CURRENT_SOURCE_DIR}/../test/perf/perf_esp.c)

idf_component_register(
    SRCS ${TAPEDECK_SOURCES}
    INCLUDE_DIRS "."
    # No REQUIRES: as the main component it may use every component, incl. managed ones.
)

# app/disk.c times the card
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=sdmmc_read_sectors" "-Wl,--wrap=sdmmc_write_sectors" "-Wl,--wrap=ff_mutex_take")
# board/usb_stick.c: a read or write of a memory stick goes in pieces of 64 KB
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=scsi_cmd_read10" "-Wl,--wrap=scsi_cmd_write10")

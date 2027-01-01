# PlatformIO treats src/ as the ESP-IDF "main" component.
file(GLOB_RECURSE TAPEDECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
# test/perf: only the firmware built with TD_PERF calls it (env:perf), the others leave it out when they link
list(APPEND TAPEDECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../test/perf/perf.c ${CMAKE_CURRENT_SOURCE_DIR}/../test/perf/perf_esp.c)

idf_component_register(
    SRCS ${TAPEDECK_SOURCES}
    INCLUDE_DIRS "."
    # No REQUIRES: as the main component it may use every component, incl. managed ones.
)

# The boards fetch nothing over https, and look for no lyrics and no covers on the internet: a secure connection takes
# tens of KB of the chip's own memory, which the deck doesn't have to spare. Without https most stations can't be had
# either, so there is no internet radio: no station list, no tuning in, and so no recording of a station. Songs that
# another deck or a music server in the house sends still play. Nor do the boards listen to the room for a song (the ear),
# or make the audio prints (slices) that it compares with: those of the group's apps are kept and passed on.
# And there is no workbench: no screen for it, and nothing is converted or given effects, so the player's decoder is the
# only one there ever is. Labels and deleting, which the same task does, go on. Take a name out to have that back.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_LYRICS_FIND=1 TD_NO_COVER_FIND=1 TD_NO_EAR=1 TD_NO_PRINTS=1 TD_NO_WORKBENCH=1)
# The Function-CoreBoard-1 does have internet radio, and https for it (platformio.ini), and so can get new firmware from GitHub, too. Its stations are found on the library
# screen, under "Add a filter" (ui/ui_find_air.h): the page of stations belongs to the deck screen, which no board has.
if(TAPEDECK_RADIO)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_RADIO_FIND=1)
else()
    # nor new firmware from GitHub, which is https too: it comes over USB
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_HTTPS=1 TD_NO_RADIO=1 TD_NO_UPDATE=1)
endif()
# Nor a deck screen, nor a play history to look at: the library is the screen, and a gear on it leads to the settings.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_DECK=1)
# And few settings: the Tape Deck group, the clock and the time zone. Nothing about recording, playing, the other
# connections or the history; what is listened to is always written down.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_FEW_SETTINGS=1)
# No DLNA either: music servers in the house can't be chosen on a board (no row for them in its settings), and the
# Tape Deck group doesn't use it.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_DLNA=1)
# Nor sound over USB: no microphone or sound card to record from, no USB speaker to play to. The socket is the memory stick's.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_USB_SOUND=1)
# Nor a greeting while it starts: the screen is plain until the library is there.
target_compile_definitions(${COMPONENT_LIB} PRIVATE TD_NO_BOOT_SCREEN=1)

# app/disk.c times the card, and keeps FatFs from looking for room from the front again
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=sdmmc_read_sectors" "-Wl,--wrap=sdmmc_write_sectors" "-Wl,--wrap=sdmmc_erase_sectors" "-Wl,--wrap=ff_mutex_take" "-Wl,--wrap=f_open" "-Wl,--wrap=f_close" "-Wl,--wrap=f_open_spot" "-Wl,--wrap=f_read" "-Wl,--wrap=f_write" "-Wl,--wrap=f_lseek" "-Wl,--wrap=f_sync")
# app/power.c: the memory's speed is left alone while the processor's changes
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=mspi_timing_change_speed_mode_cache_safe")
# play/aac_room.c: loud bass in AAC+ has room in the chip maker's decoder
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=calc_sbr_anafilterbank" "-Wl,--wrap=calc_sbr_synfilterbank")
# board/usb_stick.c: a read or write of a memory stick goes in pieces of 64 KB
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=scsi_cmd_read10" "-Wl,--wrap=scsi_cmd_write10")

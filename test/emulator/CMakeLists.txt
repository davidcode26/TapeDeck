# The libraries on an emulated ESP32-S31: test/emulator/run.sh builds this with ESP-IDF and runs it in Espressif's emulator.
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ../../components/streamdb ../../components/songid ../../components/soundscapes ../../components/audioprints)
# The chip maker's decoders are there once the firmware was built (PlatformIO fetches them); without them that one test is left out
if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/../../managed_components/espressif__esp_audio_codec)
    list(APPEND EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../managed_components/espressif__esp_audio_codec)
endif()
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tapedeck_emulator)

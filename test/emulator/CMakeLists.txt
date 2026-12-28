# The libraries on an emulated ESP32-S31: test/emulator/run.sh builds this with ESP-IDF and runs it in Espressif's emulator.
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ../../components/streamdb ../../components/songid ../../components/soundscapes ../../components/audioprints)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tapedeck_emulator)

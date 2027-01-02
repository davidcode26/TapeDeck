cmake_minimum_required(VERSION 3.16)
# The bootloader is configured in a folder of its own: with a relative path it finds no settings there and takes the defaults, without a word
if(SDKCONFIG AND NOT IS_ABSOLUTE "${SDKCONFIG}")
  message(FATAL_ERROR "SDKCONFIG is a relative path (${SDKCONFIG}): the bootloader would be built without it. Give the whole path")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The S31's ROM has a JPEG decoder with the names of LVGL's, but another version, and the linker takes the ROM's without a word:
# the first cover would crash the deck. So LVGL's gets names of its own
idf_build_set_property(COMPILE_DEFINITIONS "jd_prepare=lv_jd_prepare" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "jd_decomp=lv_jd_decomp" APPEND)
project(TapeDeck)

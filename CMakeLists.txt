# ai-noter-device - ESP-IDF project root
cmake_minimum_required(VERSION 3.16)

# Verze: jediny zdroj je tag vydani (idf.py -DPROJECT_VER=1.2.3 build).
# Bez parametru jde o vyvojovy build - nikdy se nehada z gitu.
if(NOT DEFINED PROJECT_VER)
    set(PROJECT_VER "0.0.0-dev")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ai-noter-device)

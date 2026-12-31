# ai-noter-device - ESP-IDF project root
cmake_minimum_required(VERSION 3.16)

# Verze: jediny zdroj cisla je tag vydani (idf.py -DPROJECT_VER=1.2.3 build).
# Bez parametru jde o vyvojovy build: 0.0.0-dev+<commit>, at je v portalu videt,
# co v desce bezi. Neulozene zmeny se nepoznaji. Bez gitu jen 0.0.0-dev.
if(NOT DEFINED PROJECT_VER)
    set(PROJECT_VER "0.0.0-dev")
    execute_process(COMMAND git rev-parse --short=7 HEAD
                    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
                    OUTPUT_VARIABLE go_commit OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET RESULT_VARIABLE go_git_rc)
    if(go_git_rc EQUAL 0)
        string(APPEND PROJECT_VER "+${go_commit}")
        # Novy commit nebo prepnuti vetve = nova konfigurace, jinak by verze zustala stara.
        execute_process(COMMAND git rev-parse --git-path logs/HEAD
                        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
                        OUTPUT_VARIABLE go_head_log OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        get_filename_component(go_head_log "${go_head_log}" ABSOLUTE BASE_DIR ${CMAKE_CURRENT_LIST_DIR})
        if(EXISTS "${go_head_log}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${go_head_log}")
        endif()
    endif()
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ai-noter-device)

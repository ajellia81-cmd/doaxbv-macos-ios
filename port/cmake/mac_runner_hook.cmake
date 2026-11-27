# SPDX-License-Identifier: GPL-3.0-or-later
# Included after every project() of the configure (CMAKE_PROJECT_INCLUDE). Only
# upstream's recomp-runtime project is changed, and only once all its targets
# exist: runner.cpp's main becomes doaxbv_runner_main and port/mac_entry.cpp is
# linked into recomp_program_runner (see that file). Generated game code and
# every other upstream source compile exactly as upstream builds them.
if(NOT PROJECT_NAME STREQUAL "doaxbv_recomp_runtime")
    return()
endif()

set(DOAXBV_PORT_ENTRY "$ENV{DOAXBV_PORT_ROOT}/port/mac_entry.cpp")

function(doaxbv_ios_port_hook)
    if(NOT TARGET recomp_program_runner)
        # The public test configure (no RECOMP_PROGRAM_DIR) has no runner.
        return()
    endif()
    get_property(_defs SOURCE runner.cpp PROPERTY COMPILE_DEFINITIONS)
    if("main=doaxbv_runner_main" IN_LIST _defs)
        return()
    endif()
    set_property(SOURCE runner.cpp APPEND PROPERTY COMPILE_DEFINITIONS main=doaxbv_runner_main)
    target_sources(recomp_program_runner PRIVATE "${DOAXBV_PORT_ENTRY}")
    message(STATUS "iOS port: runner.cpp main -> doaxbv_runner_main, entry ${DOAXBV_PORT_ENTRY}")
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" CALL doaxbv_ios_port_hook)

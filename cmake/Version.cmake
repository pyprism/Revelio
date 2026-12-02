# SPDX-License-Identifier: GPL-2.0-or-later
# The version comes from the release tag (v1.2.3 or 1.2.3). Nothing is hard coded.
#
# Sets REVELIO_VERSION_NUMBER (1.2.3, for packages) and REVELIO_VERSION_TEXT
# (what the application shows; "-dev" marks a build that is not a tagged release).
# -DREVELIO_VERSION=1.2.3 overrides git, which release builds do.

set(REVELIO_VERSION "" CACHE STRING "Release version; empty means read it from git tags")

if(REVELIO_VERSION)
    string(REGEX REPLACE "^v" "" REVELIO_VERSION_NUMBER "${REVELIO_VERSION}")
    set(REVELIO_VERSION_TEXT "${REVELIO_VERSION_NUMBER}")
else()
    set(REVELIO_VERSION_NUMBER 0.0.0) # no tag yet, or no git
    set(REVELIO_VERSION_TEXT 0.0.0-dev)
    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --long --match "v[0-9]*" --match "[0-9]*"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE description
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE result
            ERROR_QUIET)
        if(result EQUAL 0 AND description MATCHES "^v?([0-9]+\\.[0-9]+\\.[0-9]+)-([0-9]+)-g[0-9a-f]+$")
            set(REVELIO_VERSION_NUMBER "${CMAKE_MATCH_1}")
            if(CMAKE_MATCH_2 EQUAL 0)
                set(REVELIO_VERSION_TEXT "${CMAKE_MATCH_1}")
            else()
                set(REVELIO_VERSION_TEXT "${CMAKE_MATCH_1}-dev")
            endif()
        endif()
        # Configure again after a commit or a new tag.
        foreach(file HEAD logs/HEAD packed-refs)
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git/${file}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                    "${CMAKE_CURRENT_SOURCE_DIR}/.git/${file}")
            endif()
        endforeach()
    endif()
endif()

if(NOT REVELIO_VERSION_NUMBER MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "Version must be MAJOR.MINOR.PATCH, got '${REVELIO_VERSION}'")
endif()
message(STATUS "Revelio version ${REVELIO_VERSION_TEXT}")

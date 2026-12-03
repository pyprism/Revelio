# SPDX-License-Identifier: GPL-2.0-or-later
# EXIF and IPTC support, and XMP if the Exiv2 in use has it. A system Exiv2 is
# preferred; otherwise a pinned release is built from source (without XMP) and
# linked statically.
option(REVELIO_WITH_EXIV2 "Read image metadata with Exiv2" ON)
option(REVELIO_SYSTEM_EXIV2 "Use an installed Exiv2 if there is one" ON)
if(NOT REVELIO_WITH_EXIV2)
    return()
endif()

if(REVELIO_SYSTEM_EXIV2)
    find_package(exiv2 CONFIG QUIET)
endif()

if(NOT exiv2_FOUND)
    include(FetchContent)
    # Exiv2 declares this as an option, which a plain variable would not override.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    foreach(feature XMP PNG NLS INIH VIDEO BMFF WEBREADY CURL BROTLI)
        set(EXIV2_ENABLE_${feature} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(EXIV2_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
    set(EXIV2_BUILD_EXIV2_COMMAND OFF CACHE BOOL "" FORCE)
    set(EXIV2_BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(exiv2
        URL https://github.com/Exiv2/exiv2/archive/refs/tags/v0.28.9.tar.gz
        URL_HASH SHA256=700b76b97695b2fab4ef8c79619c68ae57d09e0c130724791cafbd39e0eb4aef
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    # Add as EXCLUDE_FROM_ALL so Exiv2's own install rules stay out of our packages.
    if(POLICY CMP0169)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_GetProperties(exiv2)
    if(NOT exiv2_POPULATED)
        FetchContent_Populate(exiv2)
        add_subdirectory(${exiv2_SOURCE_DIR} ${exiv2_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
    # Exiv2 writes its generated headers to the top of the build tree.
    target_include_directories(revelio_core SYSTEM PRIVATE
        ${exiv2_SOURCE_DIR}/include ${CMAKE_BINARY_DIR})
    # Without this MSVC would expect to import the symbols from a DLL.
    target_compile_definitions(revelio_core PRIVATE exiv2lib_STATIC)
endif()

if(TARGET Exiv2::exiv2lib)
    target_link_libraries(revelio_core PRIVATE Exiv2::exiv2lib)
elseif(TARGET exiv2lib)
    target_link_libraries(revelio_core PRIVATE exiv2lib)
else()
    message(FATAL_ERROR "Exiv2 found but no usable CMake target")
endif()
target_compile_definitions(revelio_core PRIVATE REVELIO_HAVE_EXIV2)

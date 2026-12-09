# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.22)

include(cmake/Version.cmake)
project(Revelio VERSION ${REVELIO_VERSION_NUMBER} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 6.4 is the oldest Qt we build against (Ubuntu 24.04 packages).
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Svg Network PrintSupport)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.4 REQUIRED COMPONENTS DBus)
endif()
qt_standard_project_setup()

qt_add_library(revelio_core STATIC
    src/animator.cpp src/animator.h
    src/batch.cpp src/batch.h
    src/clitool.cpp src/clitool.h
    src/colorvision.cpp src/colorvision.h
    src/colorvisiondialog.cpp src/colorvisiondialog.h
    src/commandline.cpp src/commandline.h
    src/contactsheet.cpp src/contactsheet.h
    src/dialogs.cpp src/dialogs.h
    src/extraformats.cpp src/extraformats.h
    src/extraformats_libs.cpp
    src/extraformats_system.cpp
    src/filefacts.h
    src/fileops.cpp src/fileops.h
    src/filewatcher.cpp src/filewatcher.h
    src/tools.cpp src/tools.h
    src/updatecheck.cpp src/updatecheck.h
    src/xmp.cpp src/xmp.h
    src/imagefilter.cpp src/imagefilter.h
    src/imageloader.cpp src/imageloader.h
    src/imagepipeline.cpp src/imagepipeline.h
    src/imageview.cpp src/imageview.h
    src/mainwindow.cpp src/mainwindow.h
    src/mainwindow_browse.cpp
    src/mainwindow_batch.cpp
    src/mainwindow_launch.cpp
    src/mainwindow_tabs.cpp
    src/mainwindow_url.cpp
    src/mainwindow_view.cpp
    src/mainwindow_colorvision.cpp
    src/mainwindow_edit.cpp
    src/metadata.cpp src/metadata.h
    src/playlist.cpp src/playlist.h
    src/progress.cpp src/progress.h
    src/ratings.cpp src/ratings.h
    src/settings.h
    src/settingsio.cpp src/settingsio.h
    src/mainwindow_chrome.cpp
    src/mainwindow_panels.cpp
    src/ui/canvasmarks.cpp src/ui/canvasmarks.h
    src/ui/commandpalette.cpp src/ui/commandpalette.h
    src/ui/controlbar.cpp src/ui/controlbar.h
    src/ui/icons.cpp src/ui/icons.h
    src/ui/overlay.cpp src/ui/overlay.h
    src/ui/panelheader.cpp src/ui/panelheader.h
    src/ui/shortcutsheet.cpp src/ui/shortcutsheet.h
    src/ui/startscreen.cpp src/ui/startscreen.h
    src/ui/theme.cpp src/ui/theme.h)
target_include_directories(revelio_core PUBLIC src)
target_link_libraries(revelio_core PUBLIC Qt6::Widgets Qt6::Svg Qt6::Network Qt6::PrintSupport)
if(TARGET Qt6::DBus)
    target_link_libraries(revelio_core PRIVATE Qt6::DBus)
endif()
qt_add_resources(revelio_core ui_icons PREFIX "/" FILES
    icons/ui/fit.svg icons/ui/folder.svg icons/ui/image.svg icons/ui/info.svg icons/ui/keyboard.svg
    icons/ui/more.svg icons/ui/next.svg icons/ui/paste.svg icons/ui/previous.svg icons/ui/rotate.svg
    icons/ui/search.svg icons/ui/zoom-in.svg icons/ui/zoom-out.svg
    icons/ui/close.svg icons/ui/grid.svg icons/ui/list.svg icons/ui/map.svg)
include(cmake/Exiv2.cmake)

# More image formats. macOS and Windows read them with the system's codecs. Elsewhere the
# libraries below are used when they are installed (each is optional).
if(APPLE)
    find_library(IMAGEIO_FRAMEWORK ImageIO REQUIRED)
    find_library(COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    target_link_libraries(revelio_core PRIVATE ${IMAGEIO_FRAMEWORK} ${COREGRAPHICS_FRAMEWORK}
                          ${COREFOUNDATION_FRAMEWORK})
elseif(WIN32)
    target_link_libraries(revelio_core PRIVATE windowscodecs ole32)
else()
    option(REVELIO_WITH_AVIF "Read AVIF with libavif if it is installed" ON)
    option(REVELIO_WITH_JXL "Read JPEG XL with libjxl if it is installed" ON)
    option(REVELIO_WITH_EXR "Read OpenEXR with OpenEXR if it is installed" ON)
    if(REVELIO_WITH_AVIF)
        find_package(libavif CONFIG QUIET)
        if(libavif_FOUND)
            target_link_libraries(revelio_core PRIVATE avif)
            target_compile_definitions(revelio_core PRIVATE REVELIO_HAVE_AVIF)
        endif()
    endif()
    if(REVELIO_WITH_JXL)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(LIBJXL IMPORTED_TARGET libjxl)
            if(LIBJXL_FOUND)
                target_link_libraries(revelio_core PRIVATE PkgConfig::LIBJXL)
                target_compile_definitions(revelio_core PRIVATE REVELIO_HAVE_JXL)
            endif()
        endif()
    endif()
    if(REVELIO_WITH_EXR)
        find_package(OpenEXR CONFIG QUIET)
        if(OpenEXR_FOUND AND TARGET OpenEXR::OpenEXR)
            target_link_libraries(revelio_core PRIVATE OpenEXR::OpenEXR)
            target_compile_definitions(revelio_core PRIVATE REVELIO_HAVE_EXR)
        endif()
    endif()
endif()
message(STATUS "More image formats: AVIF=${libavif_FOUND} JXL=${LIBJXL_FOUND} EXR=${OpenEXR_FOUND}")

qt_add_executable(revelio src/main.cpp)
target_compile_definitions(revelio PRIVATE REVELIO_VERSION="${REVELIO_VERSION_TEXT}")
target_link_libraries(revelio PRIVATE revelio_core)
if(REVELIO_WITH_EXIV2) # for --version
    target_compile_definitions(revelio PRIVATE REVELIO_HAVE_EXIV2)
endif()
if(WIN32)
    target_link_libraries(revelio PRIVATE shell32) # CommandLineToArgvW
endif()
qt_add_resources(revelio app_icon PREFIX "/" FILES icon/icon.png)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

include(GNUInstallDirs)

# Windows and macOS packages carry Qt with them, which needs Qt 6.5 to arrange.
# Plain builds work with older Qt; installing or packaging them must not.
if((APPLE OR WIN32) AND Qt6_VERSION VERSION_LESS 6.5)
    message(WARNING "Qt ${Qt6_VERSION}: this build cannot be packaged (Qt 6.5 or later is needed)")
    install(CODE "message(FATAL_ERROR \"Packaging needs Qt 6.5 or later, not ${Qt6_VERSION}\")")
endif()

if(APPLE)
    # Oldest macOS the app declares; Qt itself sets the real floor.
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(REVELIO_MACOS_MINIMUM ${CMAKE_OSX_DEPLOYMENT_TARGET})
    elseif(Qt6_VERSION VERSION_GREATER_EQUAL 6.12)
        set(REVELIO_MACOS_MINIMUM 14.0)
    else()
        set(REVELIO_MACOS_MINIMUM 13.0)
    endif()
    set_source_files_properties(icon/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(revelio PRIVATE icon/icon.icns)
    # The revelio command for terminals; Help > Install Command Line Tool links it.
    set_source_files_properties(packaging/macos/revelio PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(revelio PRIVATE packaging/macos/revelio)
    set_target_properties(revelio PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/Info.plist.in
        OUTPUT_NAME Revelio
        MACOSX_BUNDLE_BUNDLE_NAME Revelio
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.pyprism.Revelio
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_ICON_FILE icon.icns)
    install(TARGETS revelio BUNDLE DESTINATION .)
    install(FILES LICENSE README.md packaging/THIRD-PARTY.md DESTINATION .)
    install(DIRECTORY packaging/licenses DESTINATION .)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.5)
        qt_generate_deploy_app_script(TARGET revelio OUTPUT_SCRIPT deploy_script)
        install(SCRIPT ${deploy_script})
    endif()
    # macdeployqt modifies binaries, so apply the ad-hoc signature afterwards.
    # Apple Silicon refuses to run binaries without any signature.
    install(CODE [[
        execute_process(
            COMMAND codesign --force --deep --sign - "${CMAKE_INSTALL_PREFIX}/Revelio.app"
            COMMAND_ERROR_IS_FATAL ANY)
    ]])
elseif(WIN32)
    set_target_properties(revelio PROPERTIES WIN32_EXECUTABLE TRUE)
    target_sources(revelio PRIVATE packaging/revelio.rc)
    install(TARGETS revelio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    # revelio.com, the command for terminals: it runs revelio.exe and waits for its answer.
    add_executable(revelio-launcher packaging/windows/launcher.cpp)
    set_target_properties(revelio-launcher PROPERTIES
        OUTPUT_NAME revelio SUFFIX .com PDB_NAME revelio-launcher
        MSVC_RUNTIME_LIBRARY MultiThreaded) # no runtime libraries of its own to find
    install(TARGETS revelio-launcher RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES LICENSE README.md packaging/THIRD-PARTY.md DESTINATION .)
    install(DIRECTORY packaging/licenses DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.5)
        qt_generate_deploy_app_script(TARGET revelio OUTPUT_SCRIPT deploy_script)
        install(SCRIPT ${deploy_script})
    endif()
else()
    install(TARGETS revelio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/io.github.pyprism.Revelio.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES icon/icon.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps
        RENAME io.github.pyprism.Revelio.png)
    install(FILES LICENSE README.md packaging/THIRD-PARTY.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
    install(DIRECTORY packaging/licenses DESTINATION ${CMAKE_INSTALL_DOCDIR})
    # The manual page and shell completions of the revelio command.
    install(FILES packaging/revelio.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
    install(FILES packaging/completions/revelio.bash
        DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions RENAME revelio)
    install(FILES packaging/completions/_revelio DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/site-functions)
    install(FILES packaging/completions/revelio.fish DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d)
endif()

set(CPACK_PACKAGE_NAME revelio)
set(CPACK_PACKAGE_VENDOR "Revelio project")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Lightweight, memory-efficient image viewer")
set(CPACK_PACKAGE_CONTACT "Ashutosh Das <pyprism@users.noreply.github.com>")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_INSTALL_DIRECTORY Revelio)
set(CPACK_PACKAGE_EXECUTABLES revelio Revelio)

set(CPACK_DMG_VOLUME_NAME Revelio)
# The GPL is not an end-user agreement; do not prompt for it when mounting.
set(CPACK_DMG_SLA_USE_RESOURCE_FILE_LICENSE OFF)
set(CPACK_NSIS_DISPLAY_NAME Revelio)
set(CPACK_NSIS_PACKAGE_NAME Revelio)
set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon/icon.ico")
set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\revelio.exe")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)

# Offer Revelio in "Open with" and Windows' default apps for common image types.
# It is added to the list, not made the default: that stays the user's choice.
set(_associations jpg jpeg png gif bmp webp tif tiff ico svg)
set(_nsis_install [=[
WriteRegStr HKLM "Software\Classes\Revelio.Image" "" "Revelio image"
WriteRegStr HKLM "Software\Classes\Revelio.Image\DefaultIcon" "" "$INSTDIR\bin\revelio.exe,0"
WriteRegStr HKLM "Software\Classes\Revelio.Image\shell\open\command" "" '"$INSTDIR\bin\revelio.exe" --gather "%1"'
WriteRegStr HKLM "Software\Revelio\Capabilities" "ApplicationName" "Revelio"
WriteRegStr HKLM "Software\Revelio\Capabilities" "ApplicationDescription" "Lightweight image viewer"
WriteRegStr HKLM "Software\RegisteredApplications" "Revelio" "Software\Revelio\Capabilities"
]=])
set(_nsis_uninstall [=[
DeleteRegKey HKLM "Software\Classes\Revelio.Image"
DeleteRegKey HKLM "Software\Revelio"
DeleteRegValue HKLM "Software\RegisteredApplications" "Revelio"
]=])
foreach(_ext IN LISTS _associations)
    string(APPEND _nsis_install
        "WriteRegStr HKLM \"Software\\Revelio\\Capabilities\\FileAssociations\" \".${_ext}\" \"Revelio.Image\"\n"
        "WriteRegStr HKLM \"Software\\Classes\\.${_ext}\\OpenWithProgids\" \"Revelio.Image\" \"\"\n")
    string(APPEND _nsis_uninstall
        "DeleteRegValue HKLM \"Software\\Classes\\.${_ext}\\OpenWithProgids\" \"Revelio.Image\"\n")
endforeach()
string(APPEND _nsis_install "System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'\n")
# CPack writes these values into a script unescaped, so backslashes and quotes are escaped here.
foreach(_var _nsis_install _nsis_uninstall)
    string(REPLACE "\\" "\\\\" ${_var} "${${_var}}")
    string(REPLACE "\"" "\\\"" ${_var} "${${_var}}")
endforeach()
set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS "${_nsis_install}")
# Offer to put the bin folder (with revelio.com) on the PATH; packaging/windows holds the
# options page, on which "do not add" is chosen beforehand: the bin folder also holds Qt and runtime
# DLLs that other programs would otherwise find through the PATH.
set(CPACK_NSIS_MODIFY_PATH ON)
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows")
set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "${_nsis_uninstall}")

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_SECTION graphics)
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS qt6-image-formats-plugins)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE GPL-2.0-or-later)
# Fedora does not install weak dependencies of this kind by default; WebP and
# TIFF support must not depend on that.
set(CPACK_RPM_PACKAGE_REQUIRES qt6-qtimageformats)

include(CPack)

# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

# Each suite also writes its log to a file; some CI shells lose the console output of a failed test.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/testlogs)

foreach(name core mainwindow features actions regressions extras robust bench tabs formats commandline screens ui colorvision ratings)
    qt_add_executable(tst_${name} tst_${name}.cpp)
    target_link_libraries(tst_${name} PRIVATE revelio_core Qt6::Test)
    target_compile_definitions(tst_${name} PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    set_target_properties(tst_${name} PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    if(REVELIO_WITH_EXIV2)
        target_compile_definitions(tst_${name} PRIVATE REVELIO_HAVE_EXIV2)
    endif()
    add_test(NAME ${name} COMMAND tst_${name} -v2 -o -,txt -o ${CMAKE_BINARY_DIR}/testlogs/${name}.log,txt)
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=90000")
endforeach()

# The real program, for the command-line tests.
qt_add_executable(tst_cli tst_cli.cpp)
target_link_libraries(tst_cli PRIVATE Qt6::Test Qt6::Gui Qt6::Network)
target_compile_definitions(tst_cli PRIVATE REVELIO_EXE="$<TARGET_FILE:revelio>")
add_dependencies(tst_cli revelio)
if(WIN32)
    target_compile_definitions(tst_cli PRIVATE REVELIO_COMMAND="$<TARGET_FILE:revelio-launcher>")
    add_dependencies(tst_cli revelio-launcher)
endif()
set_target_properties(tst_cli PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
add_test(NAME cli COMMAND tst_cli -v2 -o -,txt -o ${CMAKE_BINARY_DIR}/testlogs/cli.log,txt)
set_tests_properties(cli PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=90000")

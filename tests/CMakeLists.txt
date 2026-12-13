# CONFIGURE_DEPENDS re-globs on build, so new test_*.cpp files are picked up
# without editing this file (lets parallel work add tests independently).
file(GLOB MGUI_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp)
add_executable(mgui_tests ${MGUI_TEST_SOURCES})
target_link_libraries(mgui_tests PRIVATE mgui GTest::gtest_main)
target_compile_options(mgui_tests PRIVATE /W4 /EHsc /utf-8)

include(GoogleTest)
gtest_discover_tests(mgui_tests
    DISCOVERY_TIMEOUT 60
    PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)